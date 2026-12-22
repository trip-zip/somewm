/**
 * test-transient-client - Minimal XDG shell client for transient stacking tests
 *
 * Creates an XDG toplevel (parent), then on SIGUSR1 creates a second XDG
 * toplevel with xdg_toplevel_set_parent() (child/transient). This lets Lua
 * tests control timing: set above=true on parent BEFORE the transient appears.
 *
 * - Starts with one XDG toplevel (app_id: "transient_test_parent")
 * - On SIGUSR1: creates second toplevel with set_parent (app_id: "transient_test_child")
 * - On SIGTERM: clean shutdown
 *
 * Usage: test-transient-client [--subsurfaces] [app_id [report [min_w [color [min_h [max_w
 *        [max_h [cell [stale [bounds_report [configure_history]]]]]]]]]]]
 * With a cell size, each configure is answered with the configured size
 * rounded down to whole cells, never below one cell. With a stale count N,
 * the first N configures that carry a new size are acknowledged and
 * answered with a buffer at the previous size. A bounds report holds the
 * last bounds received. A configure history appends every configured size.
 * With --late-parent, the child maps first without a parent. SIGUSR1 maps
 * the owner and SIGUSR2 links the child to it.
 * With --subsurfaces, SIGUSR1 creates or repaints a desynchronized white
 * subsurface, and SIGUSR2 destroys it. Each action writes its sequence
 * number to <report>.subsurface after a Wayland roundtrip.
 * With --resize-on-usr1 WxH[,WxH...], each SIGUSR1 draws the next size in
 * the list on its own, with no configure asking for it. A size ending in !
 * is kept: later configures are answered at it.
 * With --hints-on-usr1 MINWxMINH-MAXWxMAXH[,...], each SIGUSR1 sets the
 * next min and max size and commits without a new buffer.
 */

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <wayland-client.h>
#include "xdg-shell-client-protocol.h"

/* Globals */
static struct wl_display *g_display;
static struct wl_registry *g_registry;
static struct wl_compositor *g_compositor;
static struct wl_shm *g_shm;
static struct wl_subcompositor *g_subcompositor;
static struct wl_subsurface *g_subsurface;
static bool g_subsurfaces;
static bool g_late_parent;
static char *g_resizes;
static char *g_hints;
static bool g_hold;
static volatile sig_atomic_t g_remove_child;
static struct xdg_wm_base *g_xdg_wm_base;

static bool g_running = true;
static bool g_spawn_child = false;

/* Parent toplevel */
static struct wl_surface *g_parent_surface;
static struct xdg_surface *g_parent_xdg_surface;
static struct xdg_toplevel *g_parent_toplevel;

/* Child toplevel (created on SIGUSR1) */
static struct wl_surface *g_child_surface;
static struct xdg_surface *g_child_xdg_surface;
static struct xdg_toplevel *g_child_toplevel;

static uint32_t g_width = 200, g_height = 200;
static const char *g_configure_report, *g_bounds_report;
static const char *g_configure_history;
static uint32_t g_parent_color = 0xFF404040;
/* Commit whole cells of this size, as a terminal does; 0 commits the
 * configured size. */
static uint32_t g_cell;
/* Configures carrying a new size still to be answered at the old one. */
static uint32_t g_stale;

/* Signal handlers */
static void handle_sigterm(int sig) {
    (void)sig;
    g_running = false;
}

static void handle_sigusr1(int sig) {
    (void)sig;
    g_spawn_child = true;
}

static void handle_sigusr2(int sig) {
    (void)sig;
    g_remove_child = true;
}

/* Create a simple shared memory buffer */
static struct wl_buffer *create_buffer(uint32_t w, uint32_t h, uint32_t color) {
    int stride = w * 4;
    int size = stride * h;

    char name[] = "/tmp/test-transient-XXXXXX";
    int fd = mkstemp(name);
    if (fd < 0) {
        perror("mkstemp");
        return NULL;
    }
    unlink(name);

    if (ftruncate(fd, size) < 0) {
        perror("ftruncate");
        close(fd);
        return NULL;
    }

    uint32_t *data = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (data == MAP_FAILED) {
        perror("mmap");
        close(fd);
        return NULL;
    }

    /* Fill with specified color */
    for (int i = 0; i < (int)(w * h); i++)
        data[i] = color;
    munmap(data, size);

    struct wl_shm_pool *pool = wl_shm_create_pool(g_shm, fd, size);
    struct wl_buffer *buffer = wl_shm_pool_create_buffer(
        pool, 0, w, h, stride, WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    close(fd);

    return buffer;
}

/* xdg_surface callbacks */
static void xdg_surface_configure(void *data,
        struct xdg_surface *xdg_surface, uint32_t serial) {
    (void)data;
    xdg_surface_ack_configure(xdg_surface, serial);

    /* Attach buffer on first configure */
    struct wl_surface *surface = NULL;
    uint32_t color = 0xFF404040; /* dark gray */

    if (xdg_surface == g_parent_xdg_surface) {
        surface = g_parent_surface;
        color = g_parent_color;
    } else if (xdg_surface == g_child_xdg_surface) {
        surface = g_child_surface;
        color = 0xFF804040; /* reddish for child */
    }

    if (surface) {
        struct wl_buffer *buffer = create_buffer(g_width, g_height, color);
        if (buffer) {
            wl_surface_attach(surface, buffer, 0, 0);
            wl_surface_commit(surface);
        }
    }
}

static const struct xdg_surface_listener xdg_surface_listener = {
    .configure = xdg_surface_configure,
};

/* A test reads a report while this rewrites it, so it must never see an
 * empty file: write a temporary file and rename it over the report. A path
 * that is not a regular file, such as /dev/null, is written in place. */
static void report_write(const char *path, const char *text) {
    char tmp[1024];
    struct stat st;
    bool in_place = stat(path, &st) == 0 && !S_ISREG(st.st_mode);
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    FILE *report = fopen(in_place ? path : tmp, "w");
    if (!report || fputs(text, report) < 0 || fclose(report) != 0
            || (!in_place && rename(tmp, path) != 0))
        abort();
}

/* xdg_toplevel callbacks */
static void toplevel_configure(void *data, struct xdg_toplevel *toplevel,
        int32_t w, int32_t h, struct wl_array *states) {
    (void)data; (void)states;
    bool stale = g_stale && toplevel == g_parent_toplevel && w > 0 && h > 0
        && ((uint32_t)w != g_width || (uint32_t)h != g_height);
    if (stale)
        g_stale--;
    if (w > 0 && !stale && !g_hold) g_width = w;
    if (h > 0 && !stale && !g_hold) g_height = h;
    if (g_cell && w > 0)
        g_width = (uint32_t)w < g_cell ? g_cell : (uint32_t)w / g_cell * g_cell;
    if (g_cell && h > 0)
        g_height = (uint32_t)h < g_cell ? g_cell : (uint32_t)h / g_cell * g_cell;
    char size[32];
    snprintf(size, sizeof(size), "%d %d\n", w, h);
    if (g_configure_report && toplevel == g_parent_toplevel)
        report_write(g_configure_report, size);
    if (g_configure_history && toplevel == g_parent_toplevel) {
        FILE *report = fopen(g_configure_history, "a");
        if (!report) abort();
        fprintf(report, "%d %d\n", w, h);
        fclose(report);
    }
}

static void toplevel_close(void *data, struct xdg_toplevel *toplevel) {
    (void)data; (void)toplevel;
    g_running = false;
}

static void toplevel_configure_bounds(void *data,
        struct xdg_toplevel *toplevel, int32_t w, int32_t h) {
    (void)data;
    if (g_bounds_report && toplevel == g_parent_toplevel) {
        char size[32];
        snprintf(size, sizeof(size), "%d %d\n", w, h);
        report_write(g_bounds_report, size);
    }
}

static void toplevel_wm_capabilities(void *data,
        struct xdg_toplevel *toplevel, struct wl_array *caps) {
    (void)data; (void)toplevel; (void)caps;
}

static const struct xdg_toplevel_listener toplevel_listener = {
    .configure = toplevel_configure,
    .close = toplevel_close,
    .configure_bounds = toplevel_configure_bounds,
    .wm_capabilities = toplevel_wm_capabilities,
};

/* xdg_wm_base callbacks */
static void xdg_wm_base_ping(void *data, struct xdg_wm_base *wm_base,
        uint32_t serial) {
    (void)data;
    xdg_wm_base_pong(wm_base, serial);
}

static const struct xdg_wm_base_listener xdg_wm_base_listener = {
    .ping = xdg_wm_base_ping,
};

/* Registry callbacks */
static void registry_global(void *data, struct wl_registry *reg,
        uint32_t name, const char *interface, uint32_t version) {
    (void)data; (void)version;

    if (strcmp(interface, wl_compositor_interface.name) == 0) {
        g_compositor = wl_registry_bind(reg, name,
            &wl_compositor_interface, 4);
    } else if (strcmp(interface, wl_shm_interface.name) == 0) {
        g_shm = wl_registry_bind(reg, name, &wl_shm_interface, 1);
    } else if (strcmp(interface, wl_subcompositor_interface.name) == 0) {
        g_subcompositor = wl_registry_bind(reg, name, &wl_subcompositor_interface, 1);
    } else if (strcmp(interface, xdg_wm_base_interface.name) == 0) {
        g_xdg_wm_base = wl_registry_bind(reg, name,
            &xdg_wm_base_interface, 5);
        xdg_wm_base_add_listener(g_xdg_wm_base, &xdg_wm_base_listener, NULL);
    }
}

static void registry_global_remove(void *data, struct wl_registry *reg,
        uint32_t name) {
    (void)data; (void)reg; (void)name;
}

static const struct wl_registry_listener registry_listener = {
    .global = registry_global,
    .global_remove = registry_global_remove,
};

/* Create the child toplevel as a transient of the parent */
static void create_child(void) {
    if (g_child_surface) return; /* Already created */

    fprintf(stderr, "[test-transient-client] creating child toplevel\n");

    g_child_surface = wl_compositor_create_surface(g_compositor);

    g_child_xdg_surface = xdg_wm_base_get_xdg_surface(
        g_xdg_wm_base, g_child_surface);
    xdg_surface_add_listener(g_child_xdg_surface, &xdg_surface_listener, NULL);

    g_child_toplevel = xdg_surface_get_toplevel(g_child_xdg_surface);
    xdg_toplevel_add_listener(g_child_toplevel, &toplevel_listener, NULL);

	if (!g_late_parent)
		xdg_toplevel_set_parent(g_child_toplevel, g_parent_toplevel);
    xdg_toplevel_set_app_id(g_child_toplevel, "transient_test_child");
    xdg_toplevel_set_title(g_child_toplevel, "Transient Child");

    /* Initial commit to trigger configure */
    wl_surface_commit(g_child_surface);
    wl_display_flush(g_display);

    fprintf(stderr, "[test-transient-client] child toplevel created\n");
}

int main(int argc, char *argv[]) {
	if (argc > 1 && strcmp(argv[1], "--late-parent") == 0) {
		g_late_parent = true;
		argc--;
		argv++;
	}
    if (argc > 2 && strcmp(argv[1], "--resize-on-usr1") == 0) {
        g_resizes = argv[2];
        argc -= 2;
        argv += 2;
    }
    if (argc > 2 && strcmp(argv[1], "--hints-on-usr1") == 0) {
        g_hints = argv[2];
        argc -= 2;
        argv += 2;
    }
    if (argc > 1 && strcmp(argv[1], "--subsurfaces") == 0) {
        g_subsurfaces = true;
        argc--;
        argv++;
    }
    g_configure_report = argc > 2 ? argv[2] : NULL;
    if (argc > 4) g_parent_color = strtoul(argv[4], NULL, 16);
    if (argc > 8) g_cell = strtoul(argv[8], NULL, 10);
    if (argc > 9) g_stale = strtoul(argv[9], NULL, 10);
    g_bounds_report = argc > 10 ? argv[10] : NULL;
    g_configure_history = argc > 11 ? argv[11] : NULL;

    /* Setup signal handlers.
     * Use sigaction WITHOUT SA_RESTART so that wl_display_dispatch() returns
     * EINTR when a signal arrives. glibc's signal() sets SA_RESTART, which
     * would cause dispatch to auto-restart and never check g_spawn_child. */
    struct sigaction sa_term = { .sa_handler = handle_sigterm };
    struct sigaction sa_usr1 = { .sa_handler = handle_sigusr1 };
    sigaction(SIGTERM, &sa_term, NULL);
    sigaction(SIGINT, &sa_term, NULL);
    sigaction(SIGUSR1, &sa_usr1, NULL);
    struct sigaction sa_usr2 = { .sa_handler = handle_sigusr2 };
	if (g_subsurfaces || g_late_parent) sigaction(SIGUSR2, &sa_usr2, NULL);

    /* Connect to Wayland */
    g_display = wl_display_connect(NULL);
    if (!g_display) {
        fprintf(stderr, "Failed to connect to Wayland display\n");
        return 1;
    }

    g_registry = wl_display_get_registry(g_display);
    wl_registry_add_listener(g_registry, &registry_listener, NULL);
    wl_display_roundtrip(g_display);

    if (!g_compositor || !g_shm || !g_xdg_wm_base || (g_subsurfaces && !g_subcompositor)) {
        fprintf(stderr, "Missing required Wayland globals\n");
        return 1;
    }

    /* Create parent surface + xdg toplevel */
    g_parent_surface = wl_compositor_create_surface(g_compositor);

    g_parent_xdg_surface = xdg_wm_base_get_xdg_surface(
        g_xdg_wm_base, g_parent_surface);
    xdg_surface_add_listener(g_parent_xdg_surface, &xdg_surface_listener, NULL);

    g_parent_toplevel = xdg_surface_get_toplevel(g_parent_xdg_surface);
    xdg_toplevel_add_listener(g_parent_toplevel, &toplevel_listener, NULL);
    xdg_toplevel_set_app_id(g_parent_toplevel, argc > 1 ? argv[1] : "transient_test_parent");
    if (argc > 3)
        xdg_toplevel_set_min_size(g_parent_toplevel, atoi(argv[3]),
            argc > 5 ? atoi(argv[5]) : 0);
    if (argc > 6)
        xdg_toplevel_set_max_size(g_parent_toplevel, atoi(argv[6]),
            argc > 7 ? atoi(argv[7]) : 0);
    xdg_toplevel_set_title(g_parent_toplevel, "Transient Parent");

	/* Late-parent mode maps the child before committing the owner. */
	if (g_late_parent)
		create_child();
	else
		wl_surface_commit(g_parent_surface);
    wl_display_roundtrip(g_display);

    fprintf(stderr, "[test-transient-client] running (pid=%d)\n", getpid());

    /* Event loop using poll with timeout.
     * This allows us to check g_spawn_child between dispatches, since
     * SIGUSR1 may arrive while poll() is blocking. A short timeout ensures
     * we don't miss the signal flag. */
    while (g_running) {
		if (g_resizes && g_spawn_child) {
            g_spawn_child = false;
            if (sscanf(g_resizes, "%ux%u", &g_width, &g_height) != 2)
                abort();
            size_t len = strcspn(g_resizes, ",");
            g_hold = len && g_resizes[len - 1] == '!';
            char *next = strchr(g_resizes, ',');
            g_resizes = next ? next + 1 : g_resizes;
            struct wl_buffer *buffer = create_buffer(g_width, g_height, g_parent_color);
            if (!buffer) abort();
            wl_surface_attach(g_parent_surface, buffer, 0, 0);
            wl_surface_damage_buffer(g_parent_surface, 0, 0, g_width, g_height);
            wl_surface_commit(g_parent_surface);
        } else if (g_hints && g_spawn_child) {
            int minw, minh, maxw, maxh;
            g_spawn_child = false;
            if (sscanf(g_hints, "%dx%d-%dx%d", &minw, &minh, &maxw, &maxh) != 4)
                abort();
            char *next = strchr(g_hints, ',');
            g_hints = next ? next + 1 : g_hints;
            xdg_toplevel_set_min_size(g_parent_toplevel, minw, minh);
            xdg_toplevel_set_max_size(g_parent_toplevel, maxw, maxh);
            wl_surface_commit(g_parent_surface);
        } else if (g_late_parent && (g_spawn_child || g_remove_child)) {
			if (g_spawn_child)
				wl_surface_commit(g_parent_surface);
			if (g_remove_child)
				xdg_toplevel_set_parent(g_child_toplevel, g_parent_toplevel);
			g_spawn_child = false;
			g_remove_child = false;
		} else if (g_subsurfaces && (g_spawn_child || g_remove_child)) {
            static unsigned sequence;
            if (g_remove_child && g_child_surface) {
                wl_subsurface_destroy(g_subsurface);
                wl_surface_destroy(g_child_surface);
                g_subsurface = NULL;
                g_child_surface = NULL;
                wl_surface_commit(g_parent_surface);
            } else if (g_spawn_child && !g_child_surface) {
                g_child_surface = wl_compositor_create_surface(g_compositor);
                g_subsurface = wl_subcompositor_get_subsurface(g_subcompositor,
                    g_child_surface, g_parent_surface);
                wl_subsurface_set_position(g_subsurface, 50, 50);
                wl_subsurface_set_desync(g_subsurface);
                struct wl_buffer *buffer = create_buffer(100, 100, 0xffffffff);
                if (!buffer) abort();
                wl_surface_attach(g_child_surface, buffer, 0, 0);
                wl_surface_commit(g_child_surface);
                wl_surface_commit(g_parent_surface);
                wl_buffer_destroy(buffer);
            } else if (g_spawn_child) {
                wl_surface_damage_buffer(g_child_surface, 0, 0, 100, 100);
                wl_surface_commit(g_child_surface);
            }
            g_spawn_child = false;
            g_remove_child = false;
            if (wl_display_roundtrip(g_display) < 0) break;
            if (g_configure_report) {
                char path[1024], text[16];
                snprintf(path, sizeof(path), "%s.subsurface", g_configure_report);
                snprintf(text, sizeof(text), "%u\n", ++sequence);
                report_write(path, text);
            }
        } else if (g_spawn_child) {
            g_spawn_child = false;
            create_child();
        }

        /* Dispatch any pending events first */
        if (wl_display_dispatch_pending(g_display) == -1)
            break;

        /* Flush outgoing requests */
        if (wl_display_flush(g_display) == -1 && errno != EAGAIN)
            break;

        /* Prepare to read, dispatch pending if another thread beat us */
        while (wl_display_prepare_read(g_display) != 0) {
            if (wl_display_dispatch_pending(g_display) == -1)
                goto done;
        }

        /* Poll with 100ms timeout so we can check signal flags */
        struct pollfd pfd = {
            .fd = wl_display_get_fd(g_display),
            .events = POLLIN,
        };
        int ret = poll(&pfd, 1, 100);

        if (ret > 0) {
            wl_display_read_events(g_display);
        } else {
            wl_display_cancel_read(g_display);
        }
    }
done:

    fprintf(stderr, "[test-transient-client] shutting down\n");

    /* Cleanup child */
    if (g_subsurface) wl_subsurface_destroy(g_subsurface);
    if (g_child_toplevel) xdg_toplevel_destroy(g_child_toplevel);
    if (g_child_xdg_surface) xdg_surface_destroy(g_child_xdg_surface);
    if (g_child_surface) wl_surface_destroy(g_child_surface);

    /* Cleanup parent */
    if (g_parent_toplevel) xdg_toplevel_destroy(g_parent_toplevel);
    if (g_parent_xdg_surface) xdg_surface_destroy(g_parent_xdg_surface);
    if (g_parent_surface) wl_surface_destroy(g_parent_surface);

    /* Cleanup globals */
    if (g_xdg_wm_base) xdg_wm_base_destroy(g_xdg_wm_base);
    if (g_shm) wl_shm_destroy(g_shm);
    if (g_compositor) wl_compositor_destroy(g_compositor);
    if (g_registry) wl_registry_destroy(g_registry);
    wl_display_disconnect(g_display);

    return 0;
}
