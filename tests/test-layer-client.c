/**
 * test-layer-client - Minimal layer-shell client for deterministic testing
 *
 * Creates a layer surface, requests keyboard focus, exits on Escape or SIGTERM.
 * Unlike wofi, this starts instantly and behaves deterministically.
 *
 * Usage: test-layer-client [--namespace NAME] [--keyboard exclusive|on_demand|none]
 *                          [--inhibit-shortcuts]
 */

#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <sys/signalfd.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>
#include "keyboard-shortcuts-inhibit-unstable-v1-client-protocol.h"
#include "pointer-constraints-unstable-v1-client-protocol.h"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"

/* Globals */
static struct wl_display *g_display;
static struct wl_registry *g_registry;
static struct wl_compositor *g_compositor;
static struct wl_shm *g_shm;
static struct wl_seat *g_seat;
static struct wl_keyboard *g_keyboard;
static struct wl_pointer *g_pointer;
static struct zwlr_layer_shell_v1 *g_layer_shell;
static struct wl_surface *g_surface;
static struct zwlr_layer_surface_v1 *g_layer_surface;

static bool g_running = true;
static uint32_t g_width = 100, g_height = 100;

/* Config from args */
static const char *g_namespace = "test-layer";
static uint32_t g_keyboard_mode = 1; /* EXCLUSIVE */
static const char *g_pointer_marker = NULL;
static uint32_t g_anchor = 0;
static int32_t g_exclusive_zone = 0;
static uint32_t g_desired_w = 100, g_desired_h = 100;
static uint32_t g_layer = ZWLR_LAYER_SHELL_V1_LAYER_TOP;
static int32_t g_margin_top, g_margin_right, g_margin_bottom, g_margin_left;
static const char *g_configure_report;
static uint32_t g_color = 0x80808080;

static struct zwp_pointer_constraints_v1 *g_constraints;
static struct zwp_locked_pointer_v1 *g_lock;
static struct zwp_confined_pointer_v1 *g_confine;
static const char *g_constraint_mode;
static const char *g_constraint_marker;
static bool g_cursor_hint;
static double g_cursor_hint_x, g_cursor_hint_y;

static bool g_inhibit_shortcuts;
static struct zwp_keyboard_shortcuts_inhibit_manager_v1 *g_inhibit_manager;
static struct zwp_keyboard_shortcuts_inhibitor_v1 *g_inhibitor;

static void constraint_event(const char *event) {
    if (!g_constraint_marker) return;
    FILE *f = fopen(g_constraint_marker, "a");
    if (!f) return;
    fprintf(f, "%s\n", event);
    fclose(f);
}

static void pointer_locked(void *data, struct zwp_locked_pointer_v1 *lock) {
    (void)data;
    constraint_event("locked");
    if (!g_cursor_hint) return;
    /* The hint applies on commit; the compositor warps to it on destroy. */
    zwp_locked_pointer_v1_set_cursor_position_hint(lock,
        wl_fixed_from_double(g_cursor_hint_x), wl_fixed_from_double(g_cursor_hint_y));
    wl_surface_commit(g_surface);
    zwp_locked_pointer_v1_destroy(lock);
    g_lock = NULL;
    g_constraint_mode = NULL;
    constraint_event("released");
}

static void pointer_unlocked(void *data, struct zwp_locked_pointer_v1 *lock) {
    (void)data; (void)lock;
    constraint_event("unlocked");
}

static const struct zwp_locked_pointer_v1_listener locked_listener = {
    .locked = pointer_locked,
    .unlocked = pointer_unlocked,
};

static void pointer_confined(void *data, struct zwp_confined_pointer_v1 *confine) {
    (void)data; (void)confine;
    constraint_event("confined");
}

static void pointer_unconfined(void *data, struct zwp_confined_pointer_v1 *confine) {
    (void)data; (void)confine;
    constraint_event("unconfined");
}

static const struct zwp_confined_pointer_v1_listener confined_listener = {
    .confined = pointer_confined,
    .unconfined = pointer_unconfined,
};

/* Create a simple shared memory buffer */
static struct wl_buffer *create_buffer(void) {
    int stride = g_width * 4;
    int size = stride * g_height;

    char name[] = "/tmp/test-layer-XXXXXX";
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

    /* Default remains semi-transparent gray; fixtures may supply opaque art. */
    uint32_t *pixels = data;
    for (int i = 0; i < size / 4; i++) pixels[i] = g_color;
    munmap(data, size);

    struct wl_shm_pool *pool = wl_shm_create_pool(g_shm, fd, size);
    struct wl_buffer *buffer = wl_shm_pool_create_buffer(
        pool, 0, g_width, g_height, stride, WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    close(fd);

    return buffer;
}

/* Layer surface callbacks */
static void layer_surface_configure(void *data,
        struct zwlr_layer_surface_v1 *lsurface, uint32_t serial,
        uint32_t w, uint32_t h) {
    (void)data;
    g_width = w > 0 ? w : 100;
    g_height = h > 0 ? h : 100;
    zwlr_layer_surface_v1_ack_configure(lsurface, serial);
    if (g_configure_report) {
        FILE *f = fopen(g_configure_report, "w");
        if (f) { fprintf(f, "%u %u\n", w, h); fclose(f); }
    }

    struct wl_buffer *buffer = create_buffer();
    if (buffer) {
        wl_surface_attach(g_surface, buffer, 0, 0);
        wl_surface_commit(g_surface);
    }
}

static void layer_surface_closed(void *data,
        struct zwlr_layer_surface_v1 *lsurface) {
    (void)data;
    (void)lsurface;
    g_running = false;
}

static const struct zwlr_layer_surface_v1_listener layer_surface_listener = {
    .configure = layer_surface_configure,
    .closed = layer_surface_closed,
};

/* Keyboard callbacks */
static void keyboard_keymap(void *data, struct wl_keyboard *kbd,
        uint32_t format, int fd, uint32_t size) {
    (void)data; (void)kbd; (void)format; (void)size;
    close(fd);
}

static void keyboard_enter(void *data, struct wl_keyboard *kbd,
        uint32_t serial, struct wl_surface *surf, struct wl_array *keys) {
    (void)data; (void)kbd; (void)serial; (void)surf; (void)keys;
    fprintf(stderr, "[test-layer-client] keyboard enter\n");
}

static void keyboard_leave(void *data, struct wl_keyboard *kbd,
        uint32_t serial, struct wl_surface *surf) {
    (void)data; (void)kbd; (void)serial; (void)surf;
    fprintf(stderr, "[test-layer-client] keyboard leave\n");
}

static void keyboard_key(void *data, struct wl_keyboard *kbd,
        uint32_t serial, uint32_t time, uint32_t key, uint32_t state) {
    (void)data; (void)kbd; (void)serial; (void)time;

    /* key 1 = Escape in evdev (key + 8 = xkb keycode, Escape = 9) */
    if (key == 1 && state == WL_KEYBOARD_KEY_STATE_PRESSED) {
        fprintf(stderr, "[test-layer-client] Escape pressed, exiting\n");
        g_running = false;
    }
}

static void keyboard_modifiers(void *data, struct wl_keyboard *kbd,
        uint32_t serial, uint32_t mods_depressed, uint32_t mods_latched,
        uint32_t mods_locked, uint32_t group) {
    (void)data; (void)kbd; (void)serial;
    (void)mods_depressed; (void)mods_latched; (void)mods_locked; (void)group;
}

static void keyboard_repeat_info(void *data, struct wl_keyboard *kbd,
        int32_t rate, int32_t delay) {
    (void)data; (void)kbd; (void)rate; (void)delay;
}

static const struct wl_keyboard_listener keyboard_listener = {
    .keymap = keyboard_keymap,
    .enter = keyboard_enter,
    .leave = keyboard_leave,
    .key = keyboard_key,
    .modifiers = keyboard_modifiers,
    .repeat_info = keyboard_repeat_info,
};

/* Pointer callbacks */
static void pointer_enter(void *data, struct wl_pointer *ptr,
        uint32_t serial, struct wl_surface *surf,
        wl_fixed_t sx, wl_fixed_t sy) {
    (void)data; (void)ptr; (void)serial; (void)surf; (void)sx; (void)sy;
    if (g_constraint_mode && !g_lock && !g_confine) {
        if (!strcmp(g_constraint_mode, "lock")) {
            g_lock = zwp_pointer_constraints_v1_lock_pointer(g_constraints,
                g_surface, ptr, NULL, ZWP_POINTER_CONSTRAINTS_V1_LIFETIME_PERSISTENT);
            zwp_locked_pointer_v1_add_listener(g_lock, &locked_listener, NULL);
        } else {
            g_confine = zwp_pointer_constraints_v1_confine_pointer(g_constraints,
                g_surface, ptr, NULL, ZWP_POINTER_CONSTRAINTS_V1_LIFETIME_PERSISTENT);
            zwp_confined_pointer_v1_add_listener(g_confine, &confined_listener, NULL);
        }
        /* Commit the constraint state so its region uses the surface input area. */
        wl_surface_commit(g_surface);
    }
    fprintf(stderr, "[test-layer-client] pointer enter\n");
    if (g_pointer_marker) {
        FILE *f = fopen(g_pointer_marker, "w");
        if (f) {
            fputs("entered\n", f);
            fclose(f);
        }
    }
}

static void pointer_leave(void *data, struct wl_pointer *ptr,
        uint32_t serial, struct wl_surface *surf) {
    (void)data; (void)ptr; (void)serial; (void)surf;
    fprintf(stderr, "[test-layer-client] pointer leave\n");
}

static void pointer_motion(void *data, struct wl_pointer *ptr,
        uint32_t time, wl_fixed_t sx, wl_fixed_t sy) {
    (void)data; (void)ptr; (void)time; (void)sx; (void)sy;
}

static void pointer_button(void *data, struct wl_pointer *ptr,
        uint32_t serial, uint32_t time, uint32_t button, uint32_t state) {
    (void)data; (void)ptr; (void)serial; (void)time; (void)button; (void)state;
}

static void pointer_axis(void *data, struct wl_pointer *ptr,
        uint32_t time, uint32_t axis, wl_fixed_t value) {
    (void)data; (void)ptr; (void)time; (void)axis; (void)value;
}

static void pointer_frame(void *data, struct wl_pointer *ptr) {
    (void)data; (void)ptr;
}

static void pointer_axis_source(void *data, struct wl_pointer *ptr,
        uint32_t axis_source) {
    (void)data; (void)ptr; (void)axis_source;
}

static void pointer_axis_stop(void *data, struct wl_pointer *ptr,
        uint32_t time, uint32_t axis) {
    (void)data; (void)ptr; (void)time; (void)axis;
}

static void pointer_axis_discrete(void *data, struct wl_pointer *ptr,
        uint32_t axis, int32_t discrete) {
    (void)data; (void)ptr; (void)axis; (void)discrete;
}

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

/* Seat callbacks */
static void seat_capabilities(void *data, struct wl_seat *st,
        uint32_t caps) {
    (void)data;
    if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && !g_keyboard) {
        g_keyboard = wl_seat_get_keyboard(st);
        wl_keyboard_add_listener(g_keyboard, &keyboard_listener, NULL);
    }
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

/* Registry callbacks */
static void registry_global(void *data, struct wl_registry *reg,
        uint32_t name, const char *interface, uint32_t version) {
    (void)data; (void)version;

    if (strcmp(interface, wl_compositor_interface.name) == 0) {
        g_compositor = wl_registry_bind(reg, name,
            &wl_compositor_interface, 4);
    } else if (strcmp(interface, wl_shm_interface.name) == 0) {
        g_shm = wl_registry_bind(reg, name, &wl_shm_interface, 1);
    } else if (strcmp(interface, wl_seat_interface.name) == 0) {
        g_seat = wl_registry_bind(reg, name, &wl_seat_interface, 5);
        wl_seat_add_listener(g_seat, &seat_listener, NULL);
    } else if (strcmp(interface, zwp_pointer_constraints_v1_interface.name) == 0) {
        g_constraints = wl_registry_bind(reg, name,
            &zwp_pointer_constraints_v1_interface, 1);
    } else if (strcmp(interface, zwp_keyboard_shortcuts_inhibit_manager_v1_interface.name) == 0) {
        g_inhibit_manager = wl_registry_bind(reg, name,
            &zwp_keyboard_shortcuts_inhibit_manager_v1_interface, 1);
    } else if (strcmp(interface, zwlr_layer_shell_v1_interface.name) == 0) {
        /* Use version 1 - we don't need any v2+ features */
        uint32_t bind_version = version < 1 ? version : 1;
        g_layer_shell = wl_registry_bind(reg, name,
            &zwlr_layer_shell_v1_interface, bind_version);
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

static void print_usage(const char *prog) {
    fprintf(stderr, "Usage: %s [OPTIONS]\n", prog);
    fprintf(stderr, "  --namespace NAME      Layer surface namespace (default: test-layer)\n");
    fprintf(stderr, "  --keyboard MODE       Keyboard interactivity: exclusive|on_demand|none\n");
    fprintf(stderr, "                        (default: exclusive)\n");
    fprintf(stderr, "  --constrain MODE      Persistent pointer constraint: lock|confine\n");
    fprintf(stderr, "  --constraint-marker P Append constraint events to P\n");
    fprintf(stderr, "  --cursor-hint X,Y     With lock: set this hint, then release the lock\n");
    fprintf(stderr, "  --inhibit-shortcuts   Inhibit compositor shortcuts before the first commit\n");
    fprintf(stderr, "  SIGUSR1 drops keyboard interactivity. SIGUSR2 requests exclusive.\n");
    fprintf(stderr, "  --pointer-marker PATH Write \"entered\\n\" to PATH on wl_pointer.enter\n");
    fprintf(stderr, "  --anchor EDGES        Comma-separated anchor edges: top,bottom,left,right\n");
    fprintf(stderr, "                        (default: unanchored; compositor chooses position)\n");
    fprintf(stderr, "  --exclusive-zone N    Reserve N pixels at the anchored edge (default: 0)\n");
    fprintf(stderr, "  --layer top|overlay   Protocol layer (default: top)\n");
    fprintf(stderr, "  --margins T,R,B,L     Protocol margin inputs\n");
    fprintf(stderr, "  --color AARRGGBB      Buffer pixel colour\n");
    fprintf(stderr, "  --configure-report P Write latest configure size to P\n");
    fprintf(stderr, "  --size W,H            Surface size; 0 spans the anchored axis (default: 100,100)\n");
}

int main(int argc, char *argv[]) {
    /* Parse arguments */
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--namespace") == 0 && i + 1 < argc) {
            g_namespace = argv[++i];
        } else if (strcmp(argv[i], "--keyboard") == 0 && i + 1 < argc) {
            const char *mode = argv[++i];
            if (strcmp(mode, "exclusive") == 0) {
                g_keyboard_mode = ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE;
            } else if (strcmp(mode, "on_demand") == 0) {
                g_keyboard_mode = ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND;
            } else if (strcmp(mode, "none") == 0) {
                g_keyboard_mode = ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE;
            } else {
                fprintf(stderr, "Unknown keyboard mode: %s\n", mode);
                print_usage(argv[0]);
                return 1;
            }
        } else if (strcmp(argv[i], "--constrain") == 0 && i + 1 < argc) {
            g_constraint_mode = argv[++i];
            if (strcmp(g_constraint_mode, "lock") && strcmp(g_constraint_mode, "confine")) {
                print_usage(argv[0]);
                return 1;
            }
        } else if (strcmp(argv[i], "--inhibit-shortcuts") == 0) {
            g_inhibit_shortcuts = true;
        } else if (strcmp(argv[i], "--constraint-marker") == 0 && i + 1 < argc) {
            g_constraint_marker = argv[++i];
        } else if (strcmp(argv[i], "--cursor-hint") == 0 && i + 1 < argc) {
            if (sscanf(argv[++i], "%lf,%lf", &g_cursor_hint_x, &g_cursor_hint_y) != 2) {
                print_usage(argv[0]);
                return 1;
            }
            g_cursor_hint = true;
        } else if (strcmp(argv[i], "--color") == 0 && i + 1 < argc) {
            g_color = (uint32_t)strtoul(argv[++i], NULL, 16);
        } else if (strcmp(argv[i], "--layer") == 0 && i + 1 < argc) {
            const char *layer = argv[++i];
            if (!strcmp(layer, "overlay")) g_layer = ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY;
            else if (!strcmp(layer, "top")) g_layer = ZWLR_LAYER_SHELL_V1_LAYER_TOP;
            else return 1;
        } else if (strcmp(argv[i], "--margins") == 0 && i + 1 < argc) {
            if (sscanf(argv[++i], "%d,%d,%d,%d", &g_margin_top, &g_margin_right,
                    &g_margin_bottom, &g_margin_left) != 4) return 1;
        } else if (strcmp(argv[i], "--configure-report") == 0 && i + 1 < argc) {
            g_configure_report = argv[++i];
        } else if (strcmp(argv[i], "--pointer-marker") == 0 && i + 1 < argc) {
            g_pointer_marker = argv[++i];
        } else if (strcmp(argv[i], "--exclusive-zone") == 0 && i + 1 < argc) {
            g_exclusive_zone = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--size") == 0 && i + 1 < argc) {
            if (sscanf(argv[++i], "%u,%u", &g_desired_w, &g_desired_h) != 2) {
                print_usage(argv[0]);
                return 1;
            }
        } else if (strcmp(argv[i], "--anchor") == 0 && i + 1 < argc) {
            const char *edges = argv[++i];
            char *buf = strdup(edges);
            char *tok = strtok(buf, ",");
            while (tok) {
                if (strcmp(tok, "top") == 0)
                    g_anchor |= ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP;
                else if (strcmp(tok, "bottom") == 0)
                    g_anchor |= ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM;
                else if (strcmp(tok, "left") == 0)
                    g_anchor |= ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT;
                else if (strcmp(tok, "right") == 0)
                    g_anchor |= ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT;
                else {
                    fprintf(stderr, "Unknown anchor edge: %s\n", tok);
                    free(buf);
                    return 1;
                }
                tok = strtok(NULL, ",");
            }
            free(buf);
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            print_usage(argv[0]);
            return 0;
        } else {
            fprintf(stderr, "Unknown argument: %s\n", argv[i]);
            print_usage(argv[0]);
            return 1;
        }
    }

    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGUSR1);
    sigaddset(&mask, SIGUSR2);
    sigaddset(&mask, SIGTERM);
    sigaddset(&mask, SIGINT);
    if (sigprocmask(SIG_BLOCK, &mask, NULL) < 0) return 1;
    int signal_fd = signalfd(-1, &mask, SFD_CLOEXEC | SFD_NONBLOCK);
    if (signal_fd < 0) {
        perror("signalfd");
        return 1;
    }

    /* Connect to Wayland */
    g_display = wl_display_connect(NULL);
    if (!g_display) {
        fprintf(stderr, "Failed to connect to Wayland display\n");
        return 1;
    }

    g_registry = wl_display_get_registry(g_display);
    wl_registry_add_listener(g_registry, &registry_listener, NULL);
    wl_display_roundtrip(g_display);

    if (!g_compositor || !g_shm || !g_layer_shell
            || (g_constraint_mode && (!g_constraints || !g_seat))) {
        fprintf(stderr, "Missing required Wayland globals\n");
        return 1;
    }
    if (g_inhibit_shortcuts && (!g_inhibit_manager || !g_seat)) {
        fprintf(stderr, "Missing zwp_keyboard_shortcuts_inhibit_manager_v1 or wl_seat\n");
        return 1;
    }

    /* Create surface */
    g_surface = wl_compositor_create_surface(g_compositor);
    /* Before the first commit: no Lua property shows an inhibitor, so it must
     * exist by the time the surface can take keyboard focus. */
    if (g_inhibit_shortcuts)
        g_inhibitor = zwp_keyboard_shortcuts_inhibit_manager_v1_inhibit_shortcuts(
            g_inhibit_manager, g_surface, g_seat);

    /* Create layer surface */
    g_layer_surface = zwlr_layer_shell_v1_get_layer_surface(
        g_layer_shell, g_surface, NULL,
        g_layer, g_namespace);

    zwlr_layer_surface_v1_set_size(g_layer_surface, g_desired_w, g_desired_h);
    zwlr_layer_surface_v1_set_margin(g_layer_surface, g_margin_top,
        g_margin_right, g_margin_bottom, g_margin_left);
    if (g_anchor)
        zwlr_layer_surface_v1_set_anchor(g_layer_surface, g_anchor);
    if (g_exclusive_zone)
        zwlr_layer_surface_v1_set_exclusive_zone(g_layer_surface, g_exclusive_zone);
    zwlr_layer_surface_v1_set_keyboard_interactivity(g_layer_surface, g_keyboard_mode);
    zwlr_layer_surface_v1_add_listener(g_layer_surface, &layer_surface_listener, NULL);

    /* Initial commit to get configure event */
    wl_surface_commit(g_surface);
    wl_display_roundtrip(g_display);

    fprintf(stderr, "[test-layer-client] running (namespace=%s, keyboard=%d)\n",
        g_namespace, g_keyboard_mode);

    while (g_running) {
        if (wl_display_dispatch_pending(g_display) < 0) break;
        if (wl_display_flush(g_display) < 0 && errno != EAGAIN) break;
        struct pollfd fds[] = {
            { .fd = wl_display_get_fd(g_display), .events = POLLIN },
            { .fd = signal_fd, .events = POLLIN },
        };
        if (poll(fds, 2, -1) < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (fds[0].revents & (POLLERR | POLLHUP)) break;
        if ((fds[0].revents & POLLIN) && wl_display_dispatch(g_display) < 0) break;
        if (fds[1].revents & POLLIN) {
            struct signalfd_siginfo info;
            while (read(signal_fd, &info, sizeof(info)) == sizeof(info)) {
                if (info.ssi_signo == SIGTERM || info.ssi_signo == SIGINT) {
                    g_running = false;
                } else {
                    g_keyboard_mode = info.ssi_signo == SIGUSR1
                        ? ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE
                        : ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE;
                    zwlr_layer_surface_v1_set_keyboard_interactivity(
                        g_layer_surface, g_keyboard_mode);
                    wl_surface_commit(g_surface);
                }
            }
        }
    }
    close(signal_fd);

    fprintf(stderr, "[test-layer-client] shutting down\n");

    if (g_lock) zwp_locked_pointer_v1_destroy(g_lock);
    if (g_confine) zwp_confined_pointer_v1_destroy(g_confine);
    if (g_constraints) zwp_pointer_constraints_v1_destroy(g_constraints);
    if (g_inhibitor) zwp_keyboard_shortcuts_inhibitor_v1_destroy(g_inhibitor);
    if (g_inhibit_manager) zwp_keyboard_shortcuts_inhibit_manager_v1_destroy(g_inhibit_manager);

    /* Cleanup */
    if (g_layer_surface) zwlr_layer_surface_v1_destroy(g_layer_surface);
    if (g_surface) wl_surface_destroy(g_surface);
    if (g_keyboard) wl_keyboard_destroy(g_keyboard);
    if (g_pointer) wl_pointer_destroy(g_pointer);
    if (g_seat) wl_seat_destroy(g_seat);
    if (g_shm) wl_shm_destroy(g_shm);
    if (g_compositor) wl_compositor_destroy(g_compositor);
    if (g_layer_shell) zwlr_layer_shell_v1_destroy(g_layer_shell);
    if (g_registry) wl_registry_destroy(g_registry);
    wl_display_disconnect(g_display);

    return 0;
}
