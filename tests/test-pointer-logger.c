/**
 * test-pointer-logger - Minimal xdg_toplevel client that logs pointer events.
 *
 * Maps a normal toplevel (so the compositor gives it a titlebar) and appends a
 * line to a marker file for every wl_pointer event it receives, with decoded
 * surface-local coordinates:
 *
 *     enter <sx> <sy>
 *     motion <sx> <sy>
 *     leave
 *
 * Used by tests/test-titlebar-pointer-leak.lua (and ad-hoc) to assert that the
 * client receives NO pointer events while the cursor is over its titlebar, and
 * correct content-local coordinates while over its content.
 *
 * With --cursor WxH+HX+HY it answers every pointer enter with a solid blue
 * cursor surface of that size and hotspot (wl_pointer.set_cursor).
 *
 * With --drag-icon the first button press starts a drag with a mapped 32x32
 * icon surface (wl_data_device.start_drag), and every motion of the drag is
 * logged with its time: drag_motion <time> <sx> <sy>
 *
 * With --input-region WxH+X+Y only that box of the surface accepts input. The
 * rest is a hole, and a pointer there belongs to whatever is below.
 *
 * Usage: test-pointer-logger --app-id ID --marker PATH [--size WxH] [--cursor WxH+HX+HY]
 *                            [--drag-icon] [--input-region WxH+X+Y]
 */

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>
#include "xdg-shell-client-protocol.h"

static struct wl_display *g_display;
static struct wl_registry *g_registry;
static struct wl_compositor *g_compositor;
static struct wl_shm *g_shm;
static struct wl_seat *g_seat;
static struct wl_pointer *g_pointer;
static struct xdg_wm_base *g_xdg_wm_base;
static struct wl_surface *g_surface;
static struct xdg_surface *g_xdg_surface;
static struct xdg_toplevel *g_toplevel;

static bool g_running = true;
static int g_width = 600, g_height = 400;
static int g_cursor_w, g_cursor_h, g_cursor_hx, g_cursor_hy;
static struct wl_surface *g_cursor_surface;
static bool g_drag_icon;
static int g_input_w, g_input_h, g_input_x, g_input_y;
static struct wl_data_device_manager *g_data_device_manager;
static struct wl_data_device *g_data_device;
static struct wl_data_source *g_data_source;
static struct wl_surface *g_drag_surface;

static const char *g_app_id = "pointer_logger";
static const char *g_marker = NULL;

static void handle_signal(int sig) {
    (void)sig;
    g_running = false;
}

/* Append one decoded pointer event to the marker file. */
static void log_event(const char *fmt, ...) {
    if (!g_marker)
        return;
    FILE *f = fopen(g_marker, "a");
    if (!f)
        return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static struct wl_buffer *create_buffer(int w, int h, uint32_t pixel) {
    int stride = w * 4;
    int size = stride * h;

    char name[] = "/tmp/test-pointer-logger-XXXXXX";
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

    void *data = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (data == MAP_FAILED) {
        perror("mmap");
        close(fd);
        return NULL;
    }
    for (int i = 0; i < w * h; i++)
        ((uint32_t *)data)[i] = pixel;
    munmap(data, size);

    struct wl_shm_pool *pool = wl_shm_create_pool(g_shm, fd, size);
    struct wl_buffer *buffer = wl_shm_pool_create_buffer(
        pool, 0, w, h, stride, WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    close(fd);
    return buffer;
}

/* Pointer */
static void pointer_enter(void *data, struct wl_pointer *ptr, uint32_t serial,
        struct wl_surface *surf, wl_fixed_t sx, wl_fixed_t sy) {
    (void)data; (void)surf;
    log_event("enter %d %d", wl_fixed_to_int(sx), wl_fixed_to_int(sy));
    if (g_cursor_w > 0) {
        if (!g_cursor_surface) {
            g_cursor_surface = wl_compositor_create_surface(g_compositor);
            struct wl_buffer *buffer = create_buffer(g_cursor_w, g_cursor_h, 0xFF0000FFu);
            wl_surface_attach(g_cursor_surface, buffer, 0, 0);
            wl_surface_damage_buffer(g_cursor_surface, 0, 0, g_cursor_w, g_cursor_h);
            wl_surface_commit(g_cursor_surface);
        }
        wl_pointer_set_cursor(ptr, serial, g_cursor_surface, g_cursor_hx, g_cursor_hy);
    }
}

static void pointer_leave(void *data, struct wl_pointer *ptr, uint32_t serial,
        struct wl_surface *surf) {
    (void)data; (void)ptr; (void)serial; (void)surf;
    log_event("leave");
}

static void drag_offer(void *data, struct wl_data_device *dev, struct wl_data_offer *offer) {
    (void)data; (void)dev; (void)offer;
}

static void drag_enter(void *data, struct wl_data_device *dev, uint32_t serial,
        struct wl_surface *surface, wl_fixed_t sx, wl_fixed_t sy, struct wl_data_offer *offer) {
    (void)data; (void)dev; (void)serial; (void)surface; (void)sx; (void)sy; (void)offer;
}

static void drag_leave(void *data, struct wl_data_device *dev) {
    (void)data; (void)dev;
}

static void drag_motion(void *data, struct wl_data_device *dev, uint32_t time,
        wl_fixed_t sx, wl_fixed_t sy) {
    (void)data; (void)dev;
    log_event("drag_motion %u %d %d", time, wl_fixed_to_int(sx), wl_fixed_to_int(sy));
}

static void drag_drop(void *data, struct wl_data_device *dev) {
    (void)data; (void)dev;
}

static void drag_selection(void *data, struct wl_data_device *dev, struct wl_data_offer *offer) {
    (void)data; (void)dev; (void)offer;
}

static const struct wl_data_device_listener data_device_listener = {
    .data_offer = drag_offer,
    .enter = drag_enter,
    .leave = drag_leave,
    .motion = drag_motion,
    .drop = drag_drop,
    .selection = drag_selection,
};

static void data_source_target(void *data, struct wl_data_source *src, const char *mime_type) {
    (void)data; (void)src; (void)mime_type;
}

static void data_source_send(void *data, struct wl_data_source *src,
        const char *mime_type, int32_t fd) {
    (void)data; (void)src; (void)mime_type;
    close(fd);
}

static void data_source_cancelled(void *data, struct wl_data_source *src) {
    (void)data; (void)src;
}

static const struct wl_data_source_listener data_source_listener = {
    .target = data_source_target,
    .send = data_source_send,
    .cancelled = data_source_cancelled,
};

static void pointer_motion(void *data, struct wl_pointer *ptr, uint32_t time,
        wl_fixed_t sx, wl_fixed_t sy) {
    (void)data; (void)ptr; (void)time;
    log_event("motion %d %d", wl_fixed_to_int(sx), wl_fixed_to_int(sy));
}

static void pointer_button(void *data, struct wl_pointer *ptr, uint32_t serial,
        uint32_t time, uint32_t button, uint32_t state) {
    (void)data; (void)ptr; (void)time;
    log_event("button %u %u", button, state);
    if (g_drag_icon && !g_drag_surface && state == WL_POINTER_BUTTON_STATE_PRESSED) {
        g_drag_surface = wl_compositor_create_surface(g_compositor);
        g_data_device = wl_data_device_manager_get_data_device(g_data_device_manager, g_seat);
        wl_data_device_add_listener(g_data_device, &data_device_listener, NULL);
        g_data_source = wl_data_device_manager_create_data_source(g_data_device_manager);
        wl_data_source_add_listener(g_data_source, &data_source_listener, NULL);
        wl_data_source_offer(g_data_source, "text/plain");
        wl_data_device_start_drag(g_data_device, g_data_source, g_surface, g_drag_surface, serial);
        wl_surface_attach(g_drag_surface, create_buffer(32, 32, 0xFF00FF00u), 0, 0);
        wl_surface_damage_buffer(g_drag_surface, 0, 0, 32, 32);
        wl_surface_commit(g_drag_surface);
    }
}

static void pointer_axis(void *data, struct wl_pointer *ptr, uint32_t time,
        uint32_t axis, wl_fixed_t value) {
    (void)data; (void)ptr; (void)time;
    log_event("axis %u %d", axis, wl_fixed_to_int(value));
}

static void pointer_frame(void *data, struct wl_pointer *ptr) { (void)data; (void)ptr; }
static void pointer_axis_source(void *data, struct wl_pointer *ptr, uint32_t s) { (void)data; (void)ptr; (void)s; }
static void pointer_axis_stop(void *data, struct wl_pointer *ptr, uint32_t t, uint32_t a) { (void)data; (void)ptr; (void)t; (void)a; }
static void pointer_axis_discrete(void *data, struct wl_pointer *ptr, uint32_t a, int32_t d) { (void)data; (void)ptr; (void)a; (void)d; }

static const struct wl_pointer_listener pointer_listener = {
    .enter = pointer_enter,
    .leave = pointer_leave,
    .motion = pointer_motion,
    .button = pointer_button,
    .axis = pointer_axis,
    .frame = pointer_frame,
    .axis_source = pointer_axis_source,
    .axis_stop = pointer_axis_stop,
    .axis_discrete = pointer_axis_discrete,
};

/* Seat */
static void seat_capabilities(void *data, struct wl_seat *st, uint32_t caps) {
    (void)data;
    if ((caps & WL_SEAT_CAPABILITY_POINTER) && !g_pointer) {
        g_pointer = wl_seat_get_pointer(st);
        wl_pointer_add_listener(g_pointer, &pointer_listener, NULL);
    }
}

static void seat_name(void *data, struct wl_seat *st, const char *name) {
    (void)data; (void)st; (void)name;
}

static const struct wl_seat_listener seat_listener = {
    .capabilities = seat_capabilities,
    .name = seat_name,
};

/* xdg_surface / toplevel / wm_base */
static void xdg_surface_configure(void *data, struct xdg_surface *xs, uint32_t serial) {
    (void)data;
    xdg_surface_ack_configure(xs, serial);
    struct wl_buffer *buffer = create_buffer(g_width, g_height, 0xC0C0C0C0u);
    if (buffer) {
        wl_surface_attach(g_surface, buffer, 0, 0);
        wl_surface_damage_buffer(g_surface, 0, 0, g_width, g_height);
        wl_surface_commit(g_surface);
    }
}

static const struct xdg_surface_listener xdg_surface_listener = {
    .configure = xdg_surface_configure,
};

static void toplevel_configure(void *data, struct xdg_toplevel *t,
        int32_t w, int32_t h, struct wl_array *states) {
    (void)data; (void)t; (void)states;
    if (w > 0) g_width = w;
    if (h > 0) g_height = h;
}

static void toplevel_close(void *data, struct xdg_toplevel *t) {
    (void)data; (void)t;
    g_running = false;
}

static void toplevel_configure_bounds(void *data, struct xdg_toplevel *t, int32_t w, int32_t h) {
    (void)data; (void)t; (void)w; (void)h;
}

static void toplevel_wm_capabilities(void *data, struct xdg_toplevel *t, struct wl_array *caps) {
    (void)data; (void)t; (void)caps;
}

static const struct xdg_toplevel_listener toplevel_listener = {
    .configure = toplevel_configure,
    .close = toplevel_close,
    .configure_bounds = toplevel_configure_bounds,
    .wm_capabilities = toplevel_wm_capabilities,
};

static void xdg_wm_base_ping(void *data, struct xdg_wm_base *wm_base, uint32_t serial) {
    (void)data;
    xdg_wm_base_pong(wm_base, serial);
}

static const struct xdg_wm_base_listener xdg_wm_base_listener = {
    .ping = xdg_wm_base_ping,
};

/* Registry */
static void registry_global(void *data, struct wl_registry *reg,
        uint32_t name, const char *interface, uint32_t version) {
    (void)data; (void)version;
    if (strcmp(interface, wl_compositor_interface.name) == 0) {
        g_compositor = wl_registry_bind(reg, name, &wl_compositor_interface, 4);
    } else if (strcmp(interface, wl_shm_interface.name) == 0) {
        g_shm = wl_registry_bind(reg, name, &wl_shm_interface, 1);
    } else if (strcmp(interface, wl_data_device_manager_interface.name) == 0) {
        g_data_device_manager = wl_registry_bind(reg, name,
            &wl_data_device_manager_interface, 1);
    } else if (strcmp(interface, wl_seat_interface.name) == 0) {
        g_seat = wl_registry_bind(reg, name, &wl_seat_interface, 5);
        wl_seat_add_listener(g_seat, &seat_listener, NULL);
    } else if (strcmp(interface, xdg_wm_base_interface.name) == 0) {
        g_xdg_wm_base = wl_registry_bind(reg, name, &xdg_wm_base_interface, 5);
        xdg_wm_base_add_listener(g_xdg_wm_base, &xdg_wm_base_listener, NULL);
    }
}

static void registry_global_remove(void *data, struct wl_registry *reg, uint32_t name) {
    (void)data; (void)reg; (void)name;
}

static const struct wl_registry_listener registry_listener = {
    .global = registry_global,
    .global_remove = registry_global_remove,
};

static void print_usage(const char *prog) {
    fprintf(stderr, "Usage: %s --app-id ID --marker PATH [--size WxH] [--cursor WxH+HX+HY] [--drag-icon] [--input-region WxH+X+Y]\n", prog);
}

int main(int argc, char *argv[]) {
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--app-id") == 0 && i + 1 < argc) {
            g_app_id = argv[++i];
        } else if (strcmp(argv[i], "--marker") == 0 && i + 1 < argc) {
            g_marker = argv[++i];
        } else if (strcmp(argv[i], "--size") == 0 && i + 1 < argc) {
            int w, h;
            if (sscanf(argv[++i], "%dx%d", &w, &h) == 2 && w > 0 && h > 0) {
                g_width = w;
                g_height = h;
            }
        } else if (strcmp(argv[i], "--cursor") == 0 && i + 1 < argc) {
            if (sscanf(argv[++i], "%dx%d+%d+%d", &g_cursor_w, &g_cursor_h,
                    &g_cursor_hx, &g_cursor_hy) != 4 || g_cursor_w < 1 || g_cursor_h < 1) {
                print_usage(argv[0]);
                return 1;
            }
        } else if (strcmp(argv[i], "--input-region") == 0 && i + 1 < argc) {
            if (sscanf(argv[++i], "%dx%d+%d+%d", &g_input_w, &g_input_h,
                       &g_input_x, &g_input_y) != 4 || g_input_w <= 0 || g_input_h <= 0) {
                print_usage(argv[0]);
                return 1;
            }
        } else if (strcmp(argv[i], "--drag-icon") == 0) {
            g_drag_icon = true;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_usage(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "Unknown argument: %s\n", argv[i]);
            print_usage(argv[0]);
            return 1;
        }
    }

    struct sigaction sa = { .sa_handler = handle_signal };
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);

    g_display = wl_display_connect(NULL);
    if (!g_display) {
        fprintf(stderr, "Failed to connect to Wayland display\n");
        return 1;
    }

    g_registry = wl_display_get_registry(g_display);
    wl_registry_add_listener(g_registry, &registry_listener, NULL);
    wl_display_roundtrip(g_display);

    if (!g_compositor || !g_shm || !g_xdg_wm_base
            || (g_drag_icon && (!g_data_device_manager || !g_seat))) {
        fprintf(stderr, "Missing required Wayland globals\n");
        return 1;
    }

    g_surface = wl_compositor_create_surface(g_compositor);
    g_xdg_surface = xdg_wm_base_get_xdg_surface(g_xdg_wm_base, g_surface);
    xdg_surface_add_listener(g_xdg_surface, &xdg_surface_listener, NULL);
    g_toplevel = xdg_surface_get_toplevel(g_xdg_surface);
    xdg_toplevel_add_listener(g_toplevel, &toplevel_listener, NULL);
    xdg_toplevel_set_app_id(g_toplevel, g_app_id);
    xdg_toplevel_set_title(g_toplevel, "pointer-logger");
    if (g_input_w > 0) {
        struct wl_region *region = wl_compositor_create_region(g_compositor);
        wl_region_add(region, g_input_x, g_input_y, g_input_w, g_input_h);
        wl_surface_set_input_region(g_surface, region);
        wl_region_destroy(region);
    }

    wl_surface_commit(g_surface);
    wl_display_roundtrip(g_display);

    fprintf(stderr, "[test-pointer-logger] running (app_id=%s, marker=%s)\n",
        g_app_id, g_marker ? g_marker : "(none)");

    /* wl_display_dispatch retries its poll on EINTR, so a SIGTERM that
     * arrives after the last event would never end it. Poll with a timeout
     * and recheck g_running instead. */
    while (g_running) {
        if (wl_display_dispatch_pending(g_display) == -1)
            break;

        if (wl_display_flush(g_display) == -1 && errno != EAGAIN)
            break;

        while (wl_display_prepare_read(g_display) != 0) {
            if (wl_display_dispatch_pending(g_display) == -1)
                goto done;
        }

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

    if (g_cursor_surface) wl_surface_destroy(g_cursor_surface);
    if (g_drag_surface) wl_surface_destroy(g_drag_surface);
    if (g_data_source) wl_data_source_destroy(g_data_source);
    if (g_data_device) wl_data_device_destroy(g_data_device);
    if (g_data_device_manager) wl_data_device_manager_destroy(g_data_device_manager);
    if (g_toplevel) xdg_toplevel_destroy(g_toplevel);
    if (g_xdg_surface) xdg_surface_destroy(g_xdg_surface);
    if (g_surface) wl_surface_destroy(g_surface);
    if (g_pointer) wl_pointer_destroy(g_pointer);
    if (g_seat) wl_seat_destroy(g_seat);
    if (g_shm) wl_shm_destroy(g_shm);
    if (g_compositor) wl_compositor_destroy(g_compositor);
    if (g_xdg_wm_base) xdg_wm_base_destroy(g_xdg_wm_base);
    if (g_registry) wl_registry_destroy(g_registry);
    wl_display_disconnect(g_display);
    return 0;
}
