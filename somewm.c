/*
 * See LICENSE file for copyright and license details.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <link.h>
#include <errno.h>
#include <fcntl.h>
#include <getopt.h>
#include <stdbool.h>
#include <glib.h>
#include <glib-unix.h>
#include <libinput.h>
#include <linux/input-event-codes.h>
#include <locale.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <sys/time.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>
#include <wayland-server-core.h>
#include <wlr/backend.h>
#include <wlr/backend/headless.h>
#include <wlr/backend/libinput.h>
#include <wlr/backend/multi.h>
#include <wlr/render/allocator.h>
#include <wlr/render/wlr_renderer.h>
#include <wlr/types/wlr_alpha_modifier_v1.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_cursor_shape_v1.h>
#include <wlr/types/wlr_data_control_v1.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_drm.h>
#include <wlr/types/wlr_export_dmabuf_v1.h>
#include <wlr/types/wlr_foreign_toplevel_management_v1.h>
#include <wlr/types/wlr_ext_image_capture_source_v1.h>
#include <wlr/types/wlr_ext_image_copy_capture_v1.h>
#include <wlr/types/wlr_fractional_scale_v1.h>
#include <wlr/types/wlr_gamma_control_v1.h>
#include <wlr/types/wlr_idle_inhibit_v1.h>
#include <wlr/types/wlr_idle_notify_v1.h>
#include <wlr/types/wlr_input_device.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_keyboard_group.h>
#include <wlr/types/wlr_layer_shell_v1.h>
#include <wlr/types/wlr_linux_dmabuf_v1.h>
#include <wlr/types/wlr_linux_drm_syncobj_v1.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/types/wlr_output_management_v1.h>
#include <wlr/types/wlr_output_power_management_v1.h>
#include <wlr/types/wlr_pointer.h>
#include <wlr/types/wlr_pointer_gestures_v1.h>
#include <wlr/types/wlr_keyboard_shortcuts_inhibit_v1.h>
#include <wlr/types/wlr_pointer_constraints_v1.h>
#include <wlr/types/wlr_presentation_time.h>
#include <wlr/types/wlr_primary_selection.h>
#include <wlr/types/wlr_primary_selection_v1.h>
#include <wlr/types/wlr_relative_pointer_v1.h>
#include <wlr/types/wlr_scene.h>
#include <wlr/types/wlr_screencopy_v1.h>
#include <wlr/types/wlr_seat.h>
#include <wlr/types/wlr_server_decoration.h>
#include <wlr/types/wlr_session_lock_v1.h>
#include <wlr/types/wlr_single_pixel_buffer_v1.h>
#include <wlr/types/wlr_subcompositor.h>
#include <wlr/types/wlr_switch.h>
#include <wlr/types/wlr_tablet_pad.h>
#include <wlr/types/wlr_tablet_tool.h>
#include <wlr/types/wlr_tablet_v2.h>
#include <wlr/types/wlr_touch.h>
#include <wlr/types/wlr_viewporter.h>
#include <wlr/types/wlr_virtual_keyboard_v1.h>
#include <wlr/types/wlr_virtual_pointer_v1.h>
#include <wlr/types/wlr_xcursor_manager.h>
#include <wlr/types/wlr_xdg_activation_v1.h>
#include <wlr/types/wlr_xdg_decoration_v1.h>
#include <wlr/types/wlr_xdg_output_v1.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/util/log.h>
#include <wlr/util/region.h>
#include <wlr/xcursor.h>
#include <xkbcommon/xkbcommon.h>
#ifdef XWAYLAND
#include <wlr/xwayland.h>
#include <xcb/xcb.h>
#include <xcb/xcb_icccm.h>
#endif

#include "common/util.h"
#include "somewm_types.h"
#include "somewm_api.h"
#include "xkb.h"
#include "stack.h"
#include "wlr_compat.h"
#include "nested_inhibitor.h"
#include "sd_notify.h"
#include "globalconf.h"        /* Global configuration structure (AwesomeWM pattern) */
#include "event.h"
#include "banning.h"            /* Client visibility management (banning) */
#include "luaa.h"
#include "objects/spawn.h"  /* For spawn_child_exited */
#include "common/lualib.h"  /* For luaA_dumpstack */
#include "objects/signal.h"
#include "common/luaobject.h"  /* For luaA_object_emit_signal */
#include "objects/button.h"
#include "objects/drawin.h"
#include "objects/drawable.h"
#include "objects/screen.h"
#include "objects/output.h"
#include "objects/tag.h"
#include "objects/keygrabber.h"
#include "objects/mousegrabber.h"
#include "objects/gesture.h"
#include "objects/client.h"  /* AwesomeWM client_t (now aliased as Client) */
#include "objects/layer_surface.h"  /* Layer shell surface Lua class */
#include "objects/root.h"    /* Root button bindings */
#include "animation.h"       /* Frame-synced animation callbacks */
#include "ewmh.h"            /* EWMH support for XWayland */
#include "property.h"         /* Property system for Wayland and XWayland */
#include "shadow.h"          /* Compositor-level shadow support */
#include "ipc.h"
#include "dbus.h"

/* macros */
/* MAX and MIN are defined in x11_compat.h (included via globalconf.h) */
/* Strip "lock" modifiers that should not affect bindings:
 * CapsLock (bit 1) and NumLock/Mod2 (bit 4).
 * Without this, scroll/button bindings defined with modifiers={} fail
 * when NumLock is active because the modifier table includes "Mod2". */
#define CLEANMASK(mask)         (mask & ~WLR_MODIFIER_CAPS & ~WLR_MODIFIER_MOD2)
/* #define VISIBLEON(C, M)         ((M) && (C)->mon == (M) && ((C)->tags & (M)->tagset[(M)->seltags])) */
/* VISIBLEON macro replaced with client_on_selected_tags() for AwesomeWM compatibility */
#define LENGTH(X)               (sizeof X / sizeof X[0])

/* TAGCOUNT: Maximum tags supported (matches AwesomeWM limit of 32)
 * This is an architectural constant tied to uint32_t tag bitmasks.
 * Tags are created in Lua via awful.tag - this just defines the upper limit. */
#define TAGCOUNT (32)

/* TAGMASK: All bits set for TAGCOUNT tags. When TAGCOUNT=32, can't shift 1u<<32 (UB), use ~0u instead */
#define TAGMASK                 ((TAGCOUNT >= 32) ? ~0u : ((1u << TAGCOUNT) - 1))
#define LISTEN(E, L, H)         wl_signal_add((E), ((L)->notify = (H), (L)))
#define LISTEN_STATIC(E, H)     do { struct wl_listener *_l = ecalloc(1, sizeof(*_l)); _l->notify = (H); wl_signal_add((E), _l); } while (0)

/* Type definitions moved to somewm_types.h */

/* Tracked pointer device for runtime libinput configuration */
typedef struct {
	struct wlr_pointer *pointer;
	struct wl_listener destroy;
	struct wl_list link;
} TrackedPointer;

/* Tracked tablet device for tool-event listeners and debug logging */
typedef struct {
	struct wlr_tablet *tablet;
	struct wlr_tablet_v2_tablet *tablet_v2;
	struct wl_listener axis;
	struct wl_listener proximity;
	struct wl_listener tip;
	struct wl_listener button;
	struct wl_listener destroy;
	struct wl_list link;
} TrackedTablet;

/* Tracked tablet pad for debug logging in MVP phase */
typedef struct {
	struct wlr_tablet_pad *pad;
	struct wlr_tablet_v2_tablet_pad *pad_v2;
	struct wlr_tablet *attached_tablet;
	struct wlr_surface *current_surface;
	struct wl_listener button;
	struct wl_listener ring;
	struct wl_listener strip;
	struct wl_listener attach_tablet;
	struct wl_listener surface_destroy;
	struct wl_listener destroy;
	struct wl_list link;
} TrackedTabletPad;

typedef struct {
	struct wlr_tablet_tool *tool;
	struct wlr_tablet_v2_tablet_tool *tool_v2;
	struct wlr_tablet *tablet;
	/* Last known normalized (0..1) position and tilt, tracked per-tool so
	 * a single-axis wlr_tablet_tool_axis_event (see tabletnotifyaxis())
	 * can still resolve a full x/y or tilt_x/tilt_y pair. */
	double last_x, last_y;
	bool has_x, has_y;
	double last_tilt_x, last_tilt_y;
	bool has_tilt_x, has_tilt_y;
	struct wl_listener destroy;
	struct wl_list link;
} TrackedTabletTool;

/* Tracked touch device. wl_touch is core-protocol (gated by
 * wl_seat.capabilities, not a separate extension manager like tablet-v2),
 * so no "_v2" handle is needed here. */
typedef struct {
	struct wlr_touch *touch;
	struct wl_listener down;
	struct wl_listener up;
	struct wl_listener motion;
	struct wl_listener cancel;
	struct wl_listener frame;
	struct wl_listener destroy;
	struct wl_list link;
} TrackedTouch;

typedef struct {
	struct wlr_switch *switch_dev;
	struct wl_listener toggle;
	struct wl_listener destroy;
} TrackedSwitch;

/* function declarations */
static void applybounds(Client *c, struct wlr_box *bbox);
void arrange(Monitor *m);
static void arrangelayer(Monitor *m, struct wl_list *list,
		struct wlr_box *usable_area, int exclusive);
static void arrangelayers(Monitor *m);
static void axisnotify(struct wl_listener *listener, void *data);
static void buttonpress(struct wl_listener *listener, void *data);

/* Appearance helper functions */
static unsigned int get_border_width(void);
static const float *get_focuscolor(void);
static const float *get_bordercolor(void);
static const float *get_urgentcolor(void);

static void cleanup(void);
static void cleanupmon(struct wl_listener *listener, void *data);
static void cleanuplisteners(void);
static void closemon(Monitor *m);
static void commitlayersurfacenotify(struct wl_listener *listener, void *data);
void initialcommitnotify(struct wl_listener *listener, void *data);
void commitnotify(struct wl_listener *listener, void *data);
static void commitpopup(struct wl_listener *listener, void *data);
static void createdecoration(struct wl_listener *listener, void *data);
static void createidleinhibitor(struct wl_listener *listener, void *data);
static void createkeyboard(struct wlr_keyboard *keyboard);
static KeyboardGroup *createkeyboardgroup(void);
static void createlayersurface(struct wl_listener *listener, void *data);
static void createlocksurface(struct wl_listener *listener, void *data);
static void createmon(struct wl_listener *listener, void *data);
static void createnotify(struct wl_listener *listener, void *data);
static void createpointer(struct wlr_pointer *pointer);
static void createswitch(struct wlr_switch *sw);
static void createtablet(struct wlr_tablet *tablet);
static void createtabletpad(struct wlr_tablet_pad *pad);
static void createtouch(struct wlr_touch *touch);
static void createpointerconstraint(struct wl_listener *listener, void *data);
static void createshortcutsinhibitor(struct wl_listener *listener, void *data);
static void createpopup(struct wl_listener *listener, void *data);
void cursorconstrain(struct wlr_pointer_constraint_v1 *constraint);
static void cursorframe(struct wl_listener *listener, void *data);
static void cursorwarptohint(void);
static void destroydecoration(struct wl_listener *listener, void *data);
static void destroydrag(struct wl_listener *listener, void *data);
static void destroydragicon(struct wl_listener *listener, void *data);
static void destroyidleinhibitor(struct wl_listener *listener, void *data);
static void destroylayersurfacenotify(struct wl_listener *listener, void *data);
static void destroylock(SessionLock *lock, int unlocked);
static void destroylocksurface(struct wl_listener *listener, void *data);
static void destroynotify(struct wl_listener *listener, void *data);
static void destroypointerconstraint(struct wl_listener *listener, void *data);
static void destroysessionlock(struct wl_listener *listener, void *data);
static void destroykeyboardgroup(struct wl_listener *listener, void *data);
static void destroyswitchtracker(struct wl_listener *listener, void *data);
static void destroytrackedpointer(struct wl_listener *listener, void *data);
static void destroytrackedtablet(struct wl_listener *listener, void *data);
static void destroytrackedtabletpad(struct wl_listener *listener, void *data);
static void destroytrackedtablettool(struct wl_listener *listener, void *data);
static void destroytrackedtouch(struct wl_listener *listener, void *data);
Monitor *dirtomon(enum wlr_direction dir);
static void apply_input_settings_to_device(struct wlr_input_device *base);
void focusclient(Client *c, int lift);
void focusmon(const Arg *arg);
void focus_restore(Monitor *m);
Client *focustop(Monitor *m);
static void fullscreennotify(struct wl_listener *listener, void *data);
static void foreign_toplevel_request_activate(struct wl_listener *listener, void *data);
static void foreign_toplevel_request_close(struct wl_listener *listener, void *data);
static void foreign_toplevel_request_fullscreen(struct wl_listener *listener, void *data);
static void foreign_toplevel_request_maximize(struct wl_listener *listener, void *data);
static void foreign_toplevel_request_minimize(struct wl_listener *listener, void *data);
static void gestureswipebegin(struct wl_listener *listener, void *data);
static void gestureswipeupdate(struct wl_listener *listener, void *data);
static void gestureswipeend(struct wl_listener *listener, void *data);
static void gesturepinchbegin(struct wl_listener *listener, void *data);
static void gesturepinchupdate(struct wl_listener *listener, void *data);
static void gesturepinchend(struct wl_listener *listener, void *data);
static void gestureholdbegin(struct wl_listener *listener, void *data);
static void gestureholdend(struct wl_listener *listener, void *data);
static void gpureset(struct wl_listener *listener, void *data);
static void handlesig(int signo);
static void inputdevice(struct wl_listener *listener, void *data);
static void switchevent(struct wl_listener *listener, void *data);
static void tabletnotifyaxis(struct wl_listener *listener, void *data);
static void tabletnotifyproximity(struct wl_listener *listener, void *data);
static void tabletnotifytip(struct wl_listener *listener, void *data);
static void tabletnotifybutton(struct wl_listener *listener, void *data);
static void tabletpadnotifybutton(struct wl_listener *listener, void *data);
static void tabletpadnotifyring(struct wl_listener *listener, void *data);
static void tabletpadnotifystrip(struct wl_listener *listener, void *data);
static void tabletpadnotifyattach(struct wl_listener *listener, void *data);
static void tabletpadnotifysurfacedestroy(struct wl_listener *listener, void *data);
static void touchnotifydown(struct wl_listener *listener, void *data);
static void touchnotifymotion(struct wl_listener *listener, void *data);
static void touchnotifyup(struct wl_listener *listener, void *data);
static void touchnotifycancel(struct wl_listener *listener, void *data);
static void touchnotifyframe(struct wl_listener *listener, void *data);
static int keybinding(uint32_t mods, uint32_t keycode, xkb_keysym_t sym, xkb_keysym_t base_sym, bool is_keypress);
static void keypress(struct wl_listener *listener, void *data);
static void keypressmod(struct wl_listener *listener, void *data);
static int keyrepeat(void *data);
void killclient(const Arg *arg);
static void locksession(struct wl_listener *listener, void *data);
/* Lock/idle API declarations in somewm_api.h */
static void mapnotify(struct wl_listener *listener, void *data);
static void maximizenotify(struct wl_listener *listener, void *data);
void monocle(Monitor *m);
static void motionabsolute(struct wl_listener *listener, void *data);
void motionnotify(uint32_t time, struct wlr_input_device *device, double sx,
		double sy, double sx_unaccel, double sy_unaccel);
static void motionrelative(struct wl_listener *listener, void *data);
/* moveresize() removed - move/resize now handled by Lua mousegrabber */
static void outputmgrapply(struct wl_listener *listener, void *data);
static void outputmgrapplyortest(struct wlr_output_configuration_v1 *config, int test);
static void outputmgrtest(struct wl_listener *listener, void *data);
static void pointerfocus(Client *c, struct wlr_surface *surface,
		double sx, double sy, uint32_t time);
void printstatus(void);
static void powermgrsetmode(struct wl_listener *listener, void *data);
static void rendermon(struct wl_listener *listener, void *data);
static void requestdecorationmode(struct wl_listener *listener, void *data);
static void requeststartdrag(struct wl_listener *listener, void *data);
static void requestmonstate(struct wl_listener *listener, void *data);
void resize(Client *c, struct wlr_box geo, int interact);
void apply_geometry_to_wlroots(Client *c);
/* client_refresh() declared in objects/client.h - handles geometry, borders, focus */
void some_refresh(void);
static void run(char *startup_cmd);
static void setcursor(struct wl_listener *listener, void *data);
static void setcursorshape(struct wl_listener *listener, void *data);
/* setfloating() removed - Lua manages floating state */
void setfullscreen(Client *c, int fullscreen);
void setlayout(const Arg *arg);
void setmon(Client *c, Monitor *m, uint32_t newtags);
static void setpsel(struct wl_listener *listener, void *data);
static void setsel(struct wl_listener *listener, void *data);
static void setup(void);
void spawn(const Arg *arg);
static void startdrag(struct wl_listener *listener, void *data);
void swapstack(const Arg *arg);
void tagmon(const Arg *arg);
void tile(Monitor *m);
void togglefloating(const Arg *arg);
static void unlocksession(struct wl_listener *listener, void *data);
static void unmaplayersurfacenotify(struct wl_listener *listener, void *data);
static void unmapnotify(struct wl_listener *listener, void *data);
void updatemons(struct wl_listener *listener, void *data);
static void updatetitle(struct wl_listener *listener, void *data);
static void urgent(struct wl_listener *listener, void *data);
static void virtualkeyboard(struct wl_listener *listener, void *data);
static void virtualpointer(struct wl_listener *listener, void *data);
Monitor *xytomon(double x, double y);
void xytonode(double x, double y, struct wlr_surface **psurface,
		Client **pc, LayerSurface **pl, drawin_t **pd, drawable_t **pdrawable, double *nx, double *ny);
void zoom(const Arg *arg);

/* variables */
static pid_t child_pid = -1;
static uint32_t next_client_id = 1;

static int locked;
int running = 1;  /* Non-static so somewm_api.c can access it */
void *exclusive_focus;  /* Non-static for layer_surface keyboard focus API */
struct wl_display *dpy;
struct wl_event_loop *event_loop;
static struct wlr_backend *backend;
struct wlr_scene *scene;
struct wlr_scene_tree *layers[NUM_LAYERS];
static struct wlr_scene_tree *drag_icon;
static Client *drag_source_client;
/* Map from ZWLR_LAYER_SHELL_* constants to Lyr* enum */
static const int layermap[] = { LyrBg, LyrBottom, LyrTop, LyrOverlay };
struct wlr_renderer *drw;
struct wlr_allocator *alloc;
static struct wlr_compositor *compositor;
static struct wlr_session *session;

static struct wlr_xdg_shell *xdg_shell;
struct wlr_xdg_activation_v1 *activation;

/* XDG Activation token tracking (Wayland startup notification) */
typedef struct {
	char *token;              /* XDG activation token string */
	char *app_id;             /* Application ID from spawn */
	uint32_t timeout_id;      /* GLib timeout source ID for cleanup */
} activation_token_t;

/* Popup tracking structure for proper constraint handling */
typedef struct {
	struct wlr_xdg_popup *popup;
	struct wlr_scene_tree *root;  /* The toplevel's scene tree for coordinate calculation */
	struct wl_listener commit;
	struct wl_listener reposition;
	struct wl_listener destroy;
} Popup;

/* Pending activation tokens (matches AwesomeWM's sn_waits pattern) */
static activation_token_t *pending_tokens = NULL;
static size_t pending_tokens_len = 0;
static size_t pending_tokens_cap = 0;

/* Pipe for async SIGCHLD handling (AwesomeWM pattern) */
static int sigchld_pipe[2] = {-1, -1};
static pid_t env_export_pid = -1;
static char notify_socket_path[SD_NOTIFY_PATH_MAX];
static struct wlr_xdg_decoration_manager_v1 *xdg_decoration_mgr;
static struct wlr_idle_notifier_v1 *idle_notifier;
static struct wlr_idle_inhibit_manager_v1 *idle_inhibit_mgr;
static bool last_idle_inhibited = false;
struct wlr_layer_shell_v1 *layer_shell;
static struct wlr_output_manager_v1 *output_mgr;
static struct wlr_virtual_keyboard_manager_v1 *virtual_keyboard_mgr;
static struct wlr_virtual_pointer_manager_v1 *virtual_pointer_mgr;
static struct wlr_cursor_shape_manager_v1 *cursor_shape_mgr;
static struct wlr_output_power_manager_v1 *power_mgr;
static struct wlr_foreign_toplevel_manager_v1 *foreign_toplevel_mgr;

struct wlr_pointer_constraints_v1 *pointer_constraints;
static struct wlr_keyboard_shortcuts_inhibit_manager_v1 *shortcuts_inhibit_mgr;
static struct wlr_relative_pointer_manager_v1 *relative_pointer_mgr;
static struct wlr_pointer_constraint_v1 *active_constraint;

static struct wlr_tablet_manager_v2 *tablet_v2_mgr;

struct wlr_cursor *cursor;
/* Non-static so mousegrabber.c can access it */
struct wlr_xcursor_manager *cursor_mgr;
/* Non-static so root.cursor() in root.c can change it */
char* selected_root_cursor;

static struct wlr_scene_rect *root_bg;
static struct wlr_session_lock_manager_v1 *session_lock_mgr;
static struct wlr_scene_rect *locked_bg;
static struct wlr_session_lock_v1 *cur_lock;

struct wlr_seat *seat;
KeyboardGroup *kb_group;
static struct wl_list keyboard_groups = {
	.prev = &keyboard_groups,
	.next = &keyboard_groups,
};
static unsigned int cursor_mode;
int new_client_placement = 0; /* 0 = master (default), 1 = slave */

struct wlr_output_layout *output_layout;
static struct wlr_box sgeom;
struct wl_list mons;
static struct wl_list tracked_pointers; /* For runtime libinput config */
static struct wl_list tracked_tablets;
static struct wl_list tracked_tablet_pads;
static struct wl_list tracked_tablet_tools;
static struct wl_list tracked_touches;
Monitor *selmon;
static int in_updatemons;
static int updatemons_pending;

/* global event handlers */
static struct wl_listener cursor_axis = {.notify = axisnotify};
static struct wl_listener cursor_button = {.notify = buttonpress};
static struct wl_listener cursor_frame = {.notify = cursorframe};
static struct wl_listener cursor_motion = {.notify = motionrelative};
static struct wl_listener cursor_motion_absolute = {.notify = motionabsolute};
static struct wl_listener gpu_reset = {.notify = gpureset};
static struct wl_listener layout_change = {.notify = updatemons};
static struct wl_listener new_idle_inhibitor = {.notify = createidleinhibitor};
static struct wl_listener new_input_device = {.notify = inputdevice};
static struct wl_listener new_virtual_keyboard = {.notify = virtualkeyboard};
static struct wl_listener new_virtual_pointer = {.notify = virtualpointer};
static struct wl_listener new_pointer_constraint = {.notify = createpointerconstraint};
static struct wl_listener new_shortcuts_inhibitor = {.notify = createshortcutsinhibitor};
static struct wl_listener new_output = {.notify = createmon};
static struct wl_listener new_xdg_toplevel = {.notify = createnotify};
static struct wl_listener new_xdg_popup = {.notify = createpopup};
static struct wl_listener new_xdg_decoration = {.notify = createdecoration};
static struct wl_listener new_layer_surface = {.notify = createlayersurface};
static struct wl_listener output_mgr_apply = {.notify = outputmgrapply};
static struct wl_listener output_mgr_test = {.notify = outputmgrtest};
static struct wl_listener output_power_mgr_set_mode = {.notify = powermgrsetmode};
static struct wl_listener request_activate = {.notify = urgent};
static struct wl_listener request_cursor = {.notify = setcursor};
static struct wl_listener request_set_psel = {.notify = setpsel};
static struct wl_listener request_set_sel = {.notify = setsel};
static struct wl_listener request_set_cursor_shape = {.notify = setcursorshape};
static struct wl_listener request_start_drag = {.notify = requeststartdrag};
static struct wl_listener start_drag = {.notify = startdrag};
static struct wl_listener new_session_lock = {.notify = locksession};

/* Pointer gesture listeners and state */
static struct wlr_pointer_gestures_v1 *pointer_gestures;
static bool gesture_swipe_consumed = false;
static bool gesture_pinch_consumed = false;
static bool gesture_hold_consumed = false;
static struct wl_listener gesture_swipe_begin = {.notify = gestureswipebegin};
static struct wl_listener gesture_swipe_update = {.notify = gestureswipeupdate};
static struct wl_listener gesture_swipe_end = {.notify = gestureswipeend};
static struct wl_listener gesture_pinch_begin = {.notify = gesturepinchbegin};
static struct wl_listener gesture_pinch_update = {.notify = gesturepinchupdate};
static struct wl_listener gesture_pinch_end = {.notify = gesturepinchend};
static struct wl_listener gesture_hold_begin = {.notify = gestureholdbegin};
static struct wl_listener gesture_hold_end = {.notify = gestureholdend};

#ifdef XWAYLAND
static void activatex11(struct wl_listener *listener, void *data);
static void associatex11(struct wl_listener *listener, void *data);
static void configurex11(struct wl_listener *listener, void *data);
static void createnotifyx11(struct wl_listener *listener, void *data);
static void dissociatex11(struct wl_listener *listener, void *data);
static void sethints(struct wl_listener *listener, void *data);
static void xwaylandready(struct wl_listener *listener, void *data);
static struct wl_listener new_xwayland_surface = {.notify = createnotifyx11};
static struct wl_listener xwayland_ready = {.notify = xwaylandready};
struct wlr_xwayland *xwayland;
#endif

/* Helper functions to expose layouts array to somewm_api.c */
/* Layouts are now managed in Lua - no C layout functions needed */

/* Helper functions to expose tag system to somewm_api.c */
int
some_tagcount(void)
{
	return TAGCOUNT;
}

uint32_t
some_tagmask(void)
{
	return TAGMASK;
}

int
some_has_exclusive_focus(void)
{
	return exclusive_focus != NULL;
}

/* attempt to encapsulate suck into one file */
#include "client.h"

/* function implementations */
void
applybounds(Client *c, struct wlr_box *bbox)
{
	/* Minimum geometry must fit titlebars with at least 1px content;
	 * borders sit outside the geometry */
	int min_w = 1 + c->titlebar[CLIENT_TITLEBAR_LEFT].size
		+ c->titlebar[CLIENT_TITLEBAR_RIGHT].size;
	int min_h = 1 + c->titlebar[CLIENT_TITLEBAR_TOP].size
		+ c->titlebar[CLIENT_TITLEBAR_BOTTOM].size;
	c->geometry.width = MAX(min_w, c->geometry.width);
	c->geometry.height = MAX(min_h, c->geometry.height);

	if (c->geometry.x >= bbox->x + bbox->width)
		c->geometry.x = bbox->x + bbox->width - c->geometry.width;
	if (c->geometry.y >= bbox->y + bbox->height)
		c->geometry.y = bbox->y + bbox->height - c->geometry.height;
	if (c->geometry.x + c->geometry.width <= bbox->x)
		c->geometry.x = bbox->x;
	if (c->geometry.y + c->geometry.height <= bbox->y)
		c->geometry.y = bbox->y;
}

/* Synchronize client removal from globalconf arrays
 * NOTE: This function is currently unused as client_unmanage() handles removal.
 * Kept for reference or future use. */
static void __attribute__((unused))
sync_client_remove_from_arrays(Client *c)
{
	/* Safety check: if arrays not initialized yet, skip sync */
	if (!globalconf.clients.tab || !globalconf.stack.tab) {
		return;
	}

	/* Remove from clients array */
	foreach(elem, globalconf.clients) {
		if (*elem == c) {
			client_array_remove(&globalconf.clients, elem);
			break;
		}
	}

	/* Remove from stack array */
	foreach(elem, globalconf.stack) {
		if (*elem == c) {
			client_array_remove(&globalconf.stack, elem);
			break;
		}
	}

}

/* Synchronize tiling order change (zoom operation) */
static void
sync_tiling_reorder(Client *c)
{
	/* Safety check: if arrays not initialized yet, skip sync */
	if (!globalconf.clients.tab) {
		return;
	}

	/* Remove from current position in clients list */
	foreach(elem, globalconf.clients) {
		if (*elem == c) {
			client_array_remove(&globalconf.clients, elem);
			break;
		}
	}

	/* Add to front of clients list (push = insert at position 0) */
	client_array_push(&globalconf.clients, c);

}

/* Arrange one Awesome-compatible screen through the Lua layout engine. A
 * physical Monitor normally owns one screen, but screen.fake_add() creates
 * additional viewport objects with no Monitor pointer. */
static void
arrange_lua_screen(lua_State *L, screen_t *screen)
{
	int stack_top;

	if (!L || !screen || !screen->valid)
		return;

	stack_top = lua_gettop(L);
	lua_getglobal(L, "awful");
	if (!lua_istable(L, -1))
		goto done;
	lua_getfield(L, -1, "layout");
	if (!lua_istable(L, -1))
		goto done;
	lua_getfield(L, -1, "arrange");
	if (!lua_isfunction(L, -1))
		goto done;
	luaA_object_push(L, screen);
	if (lua_pcall(L, 1, 0, 0) != 0)
		lua_pop(L, 1);

done:
	lua_settop(L, stack_top);
}

void
arrange(Monitor *m)
{
	lua_State *L;
	screen_t *screen;
	Client *c;

	if (!m || !m->wlr_output->enabled)
		return;

	/* Get Lua state */
	L = globalconf_get_lua_State();
	if (!L)
		return;

	/* WAYLAND-SPECIFIC: Always update scene node visibility, even during initialization.
	 * Unlike X11 where windows are visible by default, Wayland scene nodes start disabled.
	 * This MUST run before any early returns to ensure clients become visible. */
	foreach(client, globalconf.clients) {
		bool visible;
		c = *client;
		if (!c->mon || c->mon != m || !c->scene)
			continue;

		visible = client_isvisible(c);
		wlr_scene_node_set_enabled(&c->scene->node, visible);
		client_set_suspended(c, !visible);
	}

	/* Safety check: if not initialized yet, skip Lua arrange but scene nodes are already updated */
	if (!globalconf.screens.tab) {
		return;
	}

	/* Find screen_t for this Monitor */
	screen = luaA_screen_get_by_monitor(L, m);
	if (!screen || !screen->valid) {
		return;
	}

	/* Arrange the physical screen first, then every fake viewport that overlaps
	 * this physical output. Without the second pass, tag changes on a fake
	 * screen update selected state but never re-run its layout. */
	arrange_lua_screen(L, screen);
	{
		int n = 64;
		screen_t *all_screens[64];
		luaA_screen_get_all(L, all_screens, &n);
		for (int i = 0; i < n; i++) {
			screen_t *candidate = all_screens[i];
			if (!candidate || candidate == screen || !candidate->valid
				|| candidate->monitor != NULL)
				continue;
			if (candidate->geometry.x < m->m.x + m->m.width
				&& candidate->geometry.x + candidate->geometry.width > m->m.x
				&& candidate->geometry.y < m->m.y + m->m.height
				&& candidate->geometry.y + candidate->geometry.height > m->m.y)
				arrange_lua_screen(L, candidate);
		}
	}

	/* Scene node visibility already updated at function start (Wayland-specific requirement) */

	/* Update fullscreen background */
	c = focustop(m);
	wlr_scene_node_set_enabled(&m->fullscreen_bg->node,
		c && c->fullscreen);

	motionnotify(0, NULL, 0, 0, 0, 0);
	some_recompute_idle_inhibit();
}

void
arrangelayer(Monitor *m, struct wl_list *list, struct wlr_box *usable_area, int exclusive)
{
	LayerSurface *l;
	struct wlr_box full_area = m->m;

	wl_list_for_each(l, list, link) {
		struct wlr_layer_surface_v1 *layer_surface = l->layer_surface;

		if (!layer_surface->initialized)
			continue;

		if (exclusive != (layer_surface->current.exclusive_zone > 0))
			continue;

		wlr_scene_layer_surface_v1_configure(l->scene_layer, &full_area, usable_area);
		wlr_scene_node_set_position(&l->popups->node, l->scene->node.x, l->scene->node.y);
	}
}

void
arrangelayers(Monitor *m)
{
	int i;
	struct wlr_box usable_area = m->m;
	LayerSurface *l;
	uint32_t layers_above_shell[] = {
		ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY,
		ZWLR_LAYER_SHELL_V1_LAYER_TOP,
	};
	if (!m->wlr_output->enabled)
		return;

	/* Arrange exclusive surfaces from top->bottom */
	for (i = 3; i >= 0; i--)
		arrangelayer(m, &m->layers[i], &usable_area, 1);

	/* Apply drawin struts (from Lua wibars) to the usable area
	 * This must happen AFTER layer shell exclusive zones but BEFORE setting m->w */
	some_monitor_apply_drawin_struts(m, &usable_area);

	if (!wlr_box_equal(&usable_area, &m->w)) {
		lua_State *L;
		screen_t *screen;

		m->w = usable_area;

		/* Update Lua screen.workarea property to match the new usable area
		 * This emits property::workarea signal so layouts get the correct workarea */
		L = globalconf_get_lua_State();
		if (L && globalconf.screens.tab) {
			screen = luaA_screen_get_by_monitor(L, m);
			if (screen) {
				screen_set_workarea(L, screen, &usable_area);
			}
		}

		arrange(m);
	}

	/* Arrange non-exlusive surfaces from top->bottom */
	for (i = 3; i >= 0; i--)
		arrangelayer(m, &m->layers[i], &usable_area, 0);

	/* Find topmost keyboard interactive layer and emit request::keyboard signal
	 * If the layer surface has a Lua object, let Lua decide whether to grant focus.
	 * Otherwise, use legacy auto-grant behavior. */
	for (i = 0; i < (int)LENGTH(layers_above_shell); i++) {
		wl_list_for_each_reverse(l, &m->layers[layers_above_shell[i]], link) {
			if (locked || !l->layer_surface->current.keyboard_interactive || !l->mapped)
				continue;

			if (l->lua_object && globalconf_L) {
				/* Emit request::keyboard signal - Lua decides whether to grant focus */
				const char *context = (l->layer_surface->current.keyboard_interactive ==
					ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE)
					? "exclusive" : "on_demand";
				layer_surface_emit_request_keyboard(l->lua_object, context);
				/* If Lua granted focus, we're done. Otherwise, continue searching. */
				if (l->lua_object->has_keyboard_focus)
					return;
			} else {
				/* Legacy behavior for surfaces without Lua objects */
				layer_surface_grant_keyboard(l);
				return;
			}
		}
	}
}

void
gestureswipebegin(struct wl_listener *listener, void *data)
{
	struct wlr_pointer_swipe_begin_event *event = data;
	wlr_idle_notifier_v1_notify_activity(idle_notifier, seat);
	gesture_swipe_consumed = luaA_gesture_check_swipe_begin(
		event->time_msec, event->fingers);
	if (!gesture_swipe_consumed)
		wlr_pointer_gestures_v1_send_swipe_begin(pointer_gestures,
			seat, event->time_msec, event->fingers);
}

void
gestureswipeupdate(struct wl_listener *listener, void *data)
{
	struct wlr_pointer_swipe_update_event *event = data;
	luaA_gesture_check_swipe_update(
		event->time_msec, event->fingers, event->dx, event->dy);
	if (!gesture_swipe_consumed)
		wlr_pointer_gestures_v1_send_swipe_update(pointer_gestures,
			seat, event->time_msec, event->dx, event->dy);
}

void
gestureswipeend(struct wl_listener *listener, void *data)
{
	struct wlr_pointer_swipe_end_event *event = data;
	luaA_gesture_check_swipe_end(event->time_msec, event->cancelled);
	if (!gesture_swipe_consumed)
		wlr_pointer_gestures_v1_send_swipe_end(pointer_gestures,
			seat, event->time_msec, event->cancelled);
	gesture_swipe_consumed = false;
}

void
gesturepinchbegin(struct wl_listener *listener, void *data)
{
	struct wlr_pointer_pinch_begin_event *event = data;
	wlr_idle_notifier_v1_notify_activity(idle_notifier, seat);
	gesture_pinch_consumed = luaA_gesture_check_pinch_begin(
		event->time_msec, event->fingers);
	if (!gesture_pinch_consumed)
		wlr_pointer_gestures_v1_send_pinch_begin(pointer_gestures,
			seat, event->time_msec, event->fingers);
}

void
gesturepinchupdate(struct wl_listener *listener, void *data)
{
	struct wlr_pointer_pinch_update_event *event = data;
	luaA_gesture_check_pinch_update(
		event->time_msec, event->fingers,
		event->dx, event->dy, event->scale, event->rotation);
	if (!gesture_pinch_consumed)
		wlr_pointer_gestures_v1_send_pinch_update(pointer_gestures,
			seat, event->time_msec,
			event->dx, event->dy, event->scale, event->rotation);
}

void
gesturepinchend(struct wl_listener *listener, void *data)
{
	struct wlr_pointer_pinch_end_event *event = data;
	luaA_gesture_check_pinch_end(event->time_msec, event->cancelled);
	if (!gesture_pinch_consumed)
		wlr_pointer_gestures_v1_send_pinch_end(pointer_gestures,
			seat, event->time_msec, event->cancelled);
	gesture_pinch_consumed = false;
}

void
gestureholdbegin(struct wl_listener *listener, void *data)
{
	struct wlr_pointer_hold_begin_event *event = data;
	wlr_idle_notifier_v1_notify_activity(idle_notifier, seat);
	gesture_hold_consumed = luaA_gesture_check_hold_begin(
		event->time_msec, event->fingers);
	if (!gesture_hold_consumed)
		wlr_pointer_gestures_v1_send_hold_begin(pointer_gestures,
			seat, event->time_msec, event->fingers);
}

void
gestureholdend(struct wl_listener *listener, void *data)
{
	struct wlr_pointer_hold_end_event *event = data;
	luaA_gesture_check_hold_end(event->time_msec, event->cancelled);
	if (!gesture_hold_consumed)
		wlr_pointer_gestures_v1_send_hold_end(pointer_gestures,
			seat, event->time_msec, event->cancelled);
	gesture_hold_consumed = false;
}

/* Root button bindings apply over the desktop: no window, no wibox, and
 * no layer surface. */
static bool
on_desktop(Client *c, LayerSurface *l, drawin_t *drawin)
{
	return !c && !l && !drawin;
}

void
axisnotify(struct wl_listener *listener, void *data)
{
	/* This event is forwarded by the cursor when a pointer emits an axis event,
	 * for example when you move the scroll wheel. */
	struct wlr_pointer_axis_event *event = data;
	wlr_idle_notifier_v1_notify_activity(idle_notifier, seat);
	some_notify_activity();

	/* Handle scroll wheel for mousebindings and the mousegrabber
	 * (AwesomeWM compatibility).
	 * Convert axis events to X11-style button 4/5/6/7 press+release events.
	 * In X11, each scroll tick generates a button press+release pair.
	 *
	 * Wayland uses "value120" for discrete scroll: one standard wheel click
	 * sends delta_discrete=±120. High-resolution mice send smaller steps
	 * (e.g. ±15 or ±30). We accumulate until a full step (±120) is reached
	 * to avoid multiple tag switches per physical wheel click. */
	if (!session_is_locked() && event->delta != 0) {
		/* NOTE: process-global accumulators shared across all pointer devices.
		 * Multi-mouse interleaving is possible but negligible in practice. */
		static int32_t scroll_acc_v = 0;
		static int32_t scroll_acc_h = 0;
		int32_t *acc;
		int ticks = 0;
		uint32_t button;

		acc = (event->orientation == WL_POINTER_AXIS_VERTICAL_SCROLL)
			? &scroll_acc_v : &scroll_acc_h;

		if (event->delta_discrete != 0) {
			/* Discrete scroll (wheel): accumulate value120 steps */
			*acc += event->delta_discrete;
			/* Count full steps (±120 each) */
			while (*acc >= 120) { ticks++; *acc -= 120; }
			while (*acc <= -120) { ticks++; *acc += 120; }
		} else {
			/* Continuous scroll (touchpad/smooth): use delta directly,
			 * one button event per axis event (no accumulation) */
			ticks = 1;
		}

		/* Reset accumulator on direction change to prevent stale state */
		if ((event->delta > 0 && *acc < 0) || (event->delta < 0 && *acc > 0))
			*acc = 0;

		/* Determine button number based on axis orientation and direction */
		if (event->orientation == WL_POINTER_AXIS_VERTICAL_SCROLL)
			button = (event->delta < 0) ? 4 : 5;
		else
			button = (event->delta < 0) ? 6 : 7;

		if (mousegrabber_isrunning()) {
			event_handle_mousegrabber_scroll(cursor->x, cursor->y,
					button, ticks);
			return; /* Don't process event further */
		}

		for (int tick = 0; tick < ticks; tick++) {
			lua_State *L = globalconf_get_lua_State();
			struct wlr_keyboard *keyboard = wlr_seat_get_keyboard(seat);
			uint32_t mods = keyboard ? wlr_keyboard_get_modifiers(keyboard) : 0;
			Client *c = NULL;
			LayerSurface *l = NULL;
			drawin_t *drawin = NULL;
			drawable_t *titlebar_drawable = NULL;
			int rel_x, rel_y;

			/* Find what's under the cursor */
			xytonode(cursor->x, cursor->y, NULL, &c, &l, &drawin, &titlebar_drawable, NULL, NULL);

			if (drawin) {
				/* Scroll on drawin (wibox) */
				rel_x = (int)cursor->x - drawin->x;
				rel_y = (int)cursor->y - drawin->y;

				/* Emit press then release (scroll is instantaneous) */
				luaA_drawin_button_check(drawin, rel_x, rel_y, button, CLEANMASK(mods), true);
				luaA_drawin_button_check(drawin, rel_x, rel_y, button, CLEANMASK(mods), false);
			} else if (c && (!client_is_unmanaged(c) || client_wants_focus(c))) {
				/* Scroll on client */
				rel_x = (int)cursor->x - c->geometry.x;
				rel_y = (int)cursor->y - c->geometry.y;

				/* Emit on titlebar drawable if applicable */
				if (titlebar_drawable) {
					luaA_drawable_button_emit(c, titlebar_drawable, rel_x, rel_y, button,
					                          CLEANMASK(mods), true);
					luaA_drawable_button_emit(c, titlebar_drawable, rel_x, rel_y, button,
					                          CLEANMASK(mods), false);
				}

				/* Emit on client (press + release) */
				luaA_client_button_check(c, rel_x, rel_y, button, CLEANMASK(mods), true);
				luaA_client_button_check(c, rel_x, rel_y, button, CLEANMASK(mods), false);
			} else if (on_desktop(c, l, drawin)) {
				/* Scroll on root/empty space */
				luaA_root_button_check(L, button, CLEANMASK(mods), cursor->x, cursor->y, true);
				luaA_root_button_check(L, button, CLEANMASK(mods), cursor->x, cursor->y, false);
			}
		}
	}

	/* An active grabber consumes the remaining axis events: axis-stop
	 * (delta == 0) frames, and a grab started inside a scroll-binding
	 * callback above (matching the equivalent buttonpress check). */
	if (mousegrabber_isrunning())
		return;

	/* Notify the client with pointer focus of the axis event. */
	wlr_seat_pointer_notify_axis(seat,
			event->time_msec, event->orientation, event->delta,
			event->delta_discrete, event->source, event->relative_direction);
}

void
buttonpress(struct wl_listener *listener, void *data)
{
	struct wlr_pointer_button_event *event = data;
	struct wlr_keyboard *keyboard;
	uint32_t mods;
	Client *c;

	wlr_idle_notifier_v1_notify_activity(idle_notifier, seat);
	some_notify_activity();

	/* Update globalconf button state tracking FIRST, before any early returns.
	 * This ensures mousegrabber callbacks receive accurate button states.
	 * Only buttons 1-3 have a slot: slots 4/5 of the X11 state mask mean
	 * scroll up/down (synthesized from axis events, never held), and
	 * BTN_SIDE/BTN_EXTRA are X11 buttons 8/9, which have no state mask bit.
	 */
	{
		int idx = -1;
		switch (event->button) {
		case 0x110: idx = 0; break;  /* BTN_LEFT -> button 1 */
		case 0x112: idx = 1; break;  /* BTN_MIDDLE -> button 2 */
		case 0x111: idx = 2; break;  /* BTN_RIGHT -> button 3 */
		}
		if (idx >= 0) {
			globalconf.button_state.buttons[idx] =
				(event->state == WL_POINTER_BUTTON_STATE_PRESSED);
		}
	}

	/* If mousegrabber is active, route event to Lua callback */
	if (event_handle_mousegrabber(cursor->x, cursor->y, 0))
		goto release;

	switch (event->state) {
	case WL_POINTER_BUTTON_STATE_PRESSED: {
		Monitor *mon;
		LayerSurface *l = NULL;
		drawin_t *drawin = NULL;
		drawable_t *titlebar_drawable = NULL;
		int rel_x, rel_y;

		cursor_mode = CurPressed;
		if (locked)
			break;

		/* Change focus if the button was _pressed_ over a client or layer surface */
		xytonode(cursor->x, cursor->y, NULL, &c, &l, &drawin, &titlebar_drawable, NULL, NULL);

		/* For Lua lock, only allow interaction with the lock surface */
		if (some_is_lua_locked() && drawin != some_get_lua_lock_surface())
			return;

		/* Get keyboard modifiers */
		keyboard = wlr_seat_get_keyboard(seat);
		mods = keyboard ? wlr_keyboard_get_modifiers(keyboard) : 0;

		/* Check if a drawin was clicked */
		if (drawin) {
			/* Calculate drawin-relative coordinates */
			rel_x = (int)cursor->x - drawin->x;
			rel_y = (int)cursor->y - drawin->y;

			/* Check drawin-specific button array (AwesomeWM-compatible two-stage emission) */
			if (luaA_drawin_button_check(drawin, rel_x, rel_y, event->button,
			                             CLEANMASK(mods), true)) {
				return;
			}

			/* Fall back to global button check */
			if (luaA_button_check(CLEANMASK(mods), event->button)) {
				return;
			}
		} else if (c && (!client_is_unmanaged(c) || client_wants_focus(c))) {
			/* Calculate client-relative coordinates */
			rel_x = (int)cursor->x - c->geometry.x;
			rel_y = (int)cursor->y - c->geometry.y;

			/* If click is on a titlebar drawable, emit button signal on it
			 * This matches AwesomeWM's event.c:76-84 where they call event_emit_button on titlebar drawable */
			if (titlebar_drawable) {
				luaA_drawable_button_emit(c, titlebar_drawable, rel_x, rel_y, event->button,
				                          CLEANMASK(mods), true);
			}

			/* Check client button array (AwesomeWM-compatible two-stage emission)
			 * This enables awful.mouse.client.move() and resize() to work via
			 * client button bindings defined in rc.lua
			 * Note: Unlike root/drawin handlers, we don't return early here.
			 * AwesomeWM always passes clicks through to clients (XCB_ALLOW_REPLAY_POINTER),
			 * so button bindings act as transparent observers, not consumers. */
			luaA_client_button_check(c, rel_x, rel_y, event->button,
			                        CLEANMASK(mods), true);
		} else if (l && l->lua_object) {
			/* Layer surface was clicked - grant keyboard focus if it wants it */
			uint32_t kb_mode = l->layer_surface->current.keyboard_interactive;
			if (kb_mode == ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_EXCLUSIVE ||
			    kb_mode == ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND) {
				/* Emit signal for Lua to observe, then grant focus */
				layer_surface_emit_request_keyboard(l->lua_object, "click");
				/* Set focus state and emit property signal */
				if (!l->lua_object->has_keyboard_focus) {
					lua_State *Ls = globalconf_get_lua_State();
					l->lua_object->has_keyboard_focus = true;
					luaA_object_push(Ls, l->lua_object);
					luaA_object_emit_signal(Ls, -1, "property::has_keyboard_focus", 0);
					lua_pop(Ls, 1);
				}
				layer_surface_grant_keyboard(l);
			}
		}

		/* Check root button bindings (only over empty desktop). A click on a
		 * wibar belongs to that wibar whether or not a widget consumed it:
		 * AwesomeWM grabs root buttons on the root window, which a wibox click
		 * never reaches. */
		if (on_desktop(c, l, drawin)) {
			lua_State *L = globalconf_get_lua_State();

			/* Check root button bindings */
			if (luaA_root_button_check(L, event->button, CLEANMASK(mods),
			                           cursor->x, cursor->y, true) > 0) {
				/* Root button binding matched and handled */
				return;
			}

			/* No root binding matched - update selmon based on cursor position */
			mon = xytomon(cursor->x, cursor->y);
			if (mon && mon != selmon) {
				selmon = mon;
				/* Emit signal so Lua knows monitor changed */
				luaA_emit_signal_global("screen::focus");
			}
		}

		/* All button bindings are handled via Lua (AwesomeWM pattern) */
		if (luaA_button_check(CLEANMASK(mods), event->button)) {
			return;
		}
		break;
	}
	case WL_POINTER_BUTTON_STATE_RELEASED: {
		LayerSurface *l = NULL;
		drawin_t *drawin = NULL;
		drawable_t *titlebar_drawable = NULL;

		/* NOTE: C-level move/resize exit handling removed - Lua mousegrabber handles this now */
		cursor_mode = CurNormal;

		/* Check if a drawin was released over */
		if (!session_is_locked()) {
			xytonode(cursor->x, cursor->y, NULL, &c, &l, &drawin, &titlebar_drawable, NULL, NULL);

			/* Get keyboard modifiers */
			keyboard = wlr_seat_get_keyboard(seat);
			mods = keyboard ? wlr_keyboard_get_modifiers(keyboard) : 0;

			if (drawin) {
				/* Calculate drawin-relative coordinates */
				int rel_x = (int)cursor->x - drawin->x;
				int rel_y = (int)cursor->y - drawin->y;

				/* Emit button release signals (AwesomeWM-compatible) */
				if (luaA_drawin_button_check(drawin, rel_x, rel_y, event->button,
				                             CLEANMASK(mods), false)) {
					goto release;
				}
			} else if (c) {
				/* Released on client - check client button bindings */
				int rel_x = (int)cursor->x - c->geometry.x;
				int rel_y = (int)cursor->y - c->geometry.y;

				/* If release is on a titlebar drawable, emit button signal on it */
				if (titlebar_drawable) {
					luaA_drawable_button_emit(c, titlebar_drawable, rel_x, rel_y, event->button,
					                          CLEANMASK(mods), false);
				}

				/* Emit button release signals on client (AwesomeWM-compatible)
				 * Like press events, releases are passed through to the client. */
				luaA_client_button_check(c, rel_x, rel_y, event->button,
				                        CLEANMASK(mods), false);
			} else if (on_desktop(c, l, drawin)) {
				/* Released on empty space - check root button bindings */
				lua_State *L = globalconf_get_lua_State();

				/* Check root button bindings for release event */
				if (luaA_root_button_check(L, event->button, CLEANMASK(mods),
				                           cursor->x, cursor->y, false) > 0) {
					/* Root button release binding matched and handled */
					goto release;
				}
			}
		}
		break;
	}
	}

	/* Don't forward button event to client if mousegrabber started during
	 * Lua callback processing (e.g., awful.mouse.client.move() grabbed it).
	 * This ensures symmetric handling: if the press was consumed by starting
	 * a mousegrabber, the client never sees either press or release. */
	if (mousegrabber_isrunning())
		goto release;

	/* If the event wasn't handled by the compositor, notify the client with
	 * pointer focus that a button press has occurred */
	wlr_seat_pointer_notify_button(seat,
			event->time_msec, event->button, event->state);
	return;

release:
	/* A release whose press reached the seat must reach it too, or wlroots
	 * keeps the button held and a drag never ends. wlroots drops a release
	 * whose press it never saw. */
	if (event->state == WL_POINTER_BUTTON_STATE_RELEASED)
		wlr_seat_pointer_notify_button(seat,
				event->time_msec, event->button, event->state);
}

void
some_recompute_idle_inhibit()
{
	bool inhibited = some_is_idle_inhibited() || some_is_lua_idle_inhibited();
	wlr_idle_notifier_v1_set_inhibited(idle_notifier, inhibited);
	some_idle_timers_set_inhibit(inhibited);

	if (inhibited != last_idle_inhibited) {
		last_idle_inhibited = inhibited;
		// Note that this will cause a call to some_is_idle_inhibited() in luaa.
		luaA_emit_signal_global("property::idle_inhibited");
	}
}

void
cleanup(void)
{
	/* Emit exit signal while Lua alive (matches AwesomeWM pattern) */
	if (globalconf_L) {
		lua_State *L = globalconf_get_lua_State();
		lua_pushboolean(L, false);
		luaA_signal_emit(L, "exit", 1);
	}

	a_dbus_cleanup();
	ipc_cleanup();

#ifdef XWAYLAND
	/* Remove XWayland listeners then destroy, matching the backend pattern.
	 * wlroots 0.19 asserts listener lists are empty at destroy time.
	 * Must happen before wl_display_destroy_clients(). */
	if (xwayland) {
		wl_list_remove(&new_xwayland_surface.link);
		wl_list_remove(&xwayland_ready.link);
		wlr_xwayland_destroy(xwayland);
		xwayland = NULL;
	}
#endif

	cleanuplisteners();

	/* Destroy Wayland clients while Lua is still alive so signal handlers work. */
	wl_display_destroy_clients(dpy);

	/* Cleanup wallpaper cache before destroying scene */
	wallpaper_cache_cleanup();

	/* Free animations before Lua state (they hold registry refs) */
	animation_cleanup();

	/* Close Lua after clients are destroyed (matches AwesomeWM pattern) */
	luaA_cleanup();

	if (child_pid > 0) {
		kill(-child_pid, SIGTERM);
		waitpid(child_pid, NULL, 0);
	}
	wlr_xcursor_manager_destroy(cursor_mgr);

	free(selected_root_cursor);

	destroykeyboardgroup(&kb_group->destroy, NULL);

	/* Remove backend listeners immediately before destroying backend.
	 * wlroots asserts that all listeners are removed at destruction time. */
	wl_list_remove(&new_output.link);
	wl_list_remove(&new_input_device.link);

	/* If it's not destroyed manually, it will cause a use-after-free of wlr_seat.
	 * Destroy it until it's fixed on the wlroots side */
	wlr_backend_destroy(backend);

	wl_display_destroy(dpy);
	/* Destroy after the wayland display (when the monitors are already destroyed)
	   to avoid destroying them with an invalid scene output. */
	wlr_scene_node_destroy(&scene->tree.node);
}

void
cleanupmon(struct wl_listener *listener, void *data)
{
	Monitor *m = wl_container_of(listener, m, destroy);
	LayerSurface *l, *tmp;
	size_t i;

	wlr_log(WLR_ERROR, "[HOTPLUG] cleanupmon: %s remaining_mons=%d",
		m->wlr_output->name, wl_list_length(&mons) - 1);

	/* Block updatemons() until this monitor is out of mons and the layout.
	 * A Lua handler below can call it (an o.scale write does), and once the
	 * screen is removed it creates a new screen for the dying monitor.
	 * Via layout::change from wlr_output_layout_remove it can also add commit
	 * listeners (presentation_time, gamma) to the output being destroyed,
	 * which fails an assertion in wlr_output_finish(). */
	in_updatemons = 1;

	/* Find and remove screen BEFORE destroying monitor data (AwesomeWM pattern)
	 * This emits instance-level "removed" signal and relocates clients.
	 * Also emit viewports and primary_changed signals as needed. */
	if (globalconf_L) {
		screen_t *screen = luaA_screen_get_by_monitor(globalconf_L, m);
		if (screen) {
			/* Check if this screen was the primary before removing it */
			screen_t *old_primary = luaA_screen_get_primary_screen(globalconf_L);
			bool was_primary = (old_primary == screen);

			screen_removed(globalconf_L, screen);
			luaA_screen_emit_viewports(globalconf_L);

			/* If removed screen was primary, emit primary_changed on new primary */
			if (was_primary) {
				screen_t *new_primary = luaA_screen_get_primary_screen(globalconf_L);
				if (new_primary && new_primary != screen) {
					luaA_screen_emit_primary_changed(globalconf_L, new_primary);
				}
			}

			/* Emit property::screen on output (screen→nil) */
			if (m->output) {
				luaA_object_push(globalconf_L, m->output);
				luaA_object_emit_signal(globalconf_L, -1, "property::screen", 0);
				lua_pop(globalconf_L, 1);
			}
		}
	}

	/* Invalidate output Lua object before destroying monitor data */
	if (globalconf_L && m->output) {
		luaA_object_push(globalconf_L, m->output);
		luaA_class_emit_signal(globalconf_L, &output_class, "removed", 1);
		luaA_output_invalidate(globalconf_L, m->output);
		m->output = NULL;
	}

	/* m->layers[i] are intentionally not unlinked */
	for (i = 0; i < LENGTH(m->layers); i++) {
		wl_list_for_each_safe(l, tmp, &m->layers[i], link)
			wlr_layer_surface_v1_destroy(l->layer_surface);
	}

	wl_list_remove(&m->destroy.link);
	wl_list_remove(&m->frame.link);
	wl_list_remove(&m->link);
	wl_list_remove(&m->request_state.link);
	if (m->lock_surface)
		destroylocksurface(&m->destroy_lock_surface, NULL);
	m->wlr_output->data = NULL;
	wlr_scene_output_destroy(m->scene_output);
	wlr_output_layout_remove(output_layout, m->wlr_output);
	in_updatemons = 0;

	closemon(m);
	wlr_scene_node_destroy(&m->fullscreen_bg->node);
	free(m);

	if (updatemons_pending) {
		updatemons_pending = 0;
		updatemons(NULL, NULL);
	}
}

void
cleanuplisteners(void)
{
	wl_list_remove(&cursor_axis.link);
	wl_list_remove(&cursor_button.link);
	wl_list_remove(&cursor_frame.link);
	wl_list_remove(&cursor_motion.link);
	wl_list_remove(&cursor_motion_absolute.link);
	wl_list_remove(&gesture_swipe_begin.link);
	wl_list_remove(&gesture_swipe_update.link);
	wl_list_remove(&gesture_swipe_end.link);
	wl_list_remove(&gesture_pinch_begin.link);
	wl_list_remove(&gesture_pinch_update.link);
	wl_list_remove(&gesture_pinch_end.link);
	wl_list_remove(&gesture_hold_begin.link);
	wl_list_remove(&gesture_hold_end.link);
	wl_list_remove(&gpu_reset.link);
	wl_list_remove(&new_idle_inhibitor.link);
	wl_list_remove(&layout_change.link);
	/* NOTE: new_input_device and new_output are removed in cleanup()
	 * immediately before wlr_backend_destroy() to satisfy wlroots
	 * assertions that require all backend listeners to be present until
	 * backend destruction. */
	wl_list_remove(&new_virtual_keyboard.link);
	wl_list_remove(&new_virtual_pointer.link);
	wl_list_remove(&new_pointer_constraint.link);
	wl_list_remove(&new_shortcuts_inhibitor.link);
	wl_list_remove(&new_xdg_toplevel.link);
	wl_list_remove(&new_xdg_decoration.link);
	wl_list_remove(&new_xdg_popup.link);
	wl_list_remove(&new_layer_surface.link);
	wl_list_remove(&output_mgr_apply.link);
	wl_list_remove(&output_mgr_test.link);
	wl_list_remove(&output_power_mgr_set_mode.link);
	wl_list_remove(&request_activate.link);
	wl_list_remove(&request_cursor.link);
	wl_list_remove(&request_set_psel.link);
	wl_list_remove(&request_set_sel.link);
	wl_list_remove(&request_set_cursor_shape.link);
	wl_list_remove(&request_start_drag.link);
	wl_list_remove(&start_drag.link);
	wl_list_remove(&new_session_lock.link);
	/* NOTE: XWayland listeners are removed in cleanup() immediately before
	 * wlr_xwayland_destroy(), matching the backend listener pattern. */
}

void
closemon(Monitor *m)
{
	/* update selmon if needed and
	 * move closed monitor's clients to the focused one */
	Client *c;
	int nclients = 0;

	if (wl_list_empty(&mons)) {
		selmon = NULL;
	} else if (m == selmon) {
		/* Find next enabled monitor (properly iterate the list) */
		Monitor *iter;
		selmon = NULL;
		wl_list_for_each(iter, &mons, link) {
			if (iter != m && iter->wlr_output->enabled) {
				selmon = iter;
				break;
			}
		}
	}

	foreach(client, globalconf.clients) {
		c = *client;
		if (some_client_get_floating(c) && c->geometry.x > m->m.width)
			resize(c, (struct wlr_box){.x = c->geometry.x - m->w.width, .y = c->geometry.y,
					.width = c->geometry.width, .height = c->geometry.height}, 0);
		if (c->mon == m) {
			nclients++;
			setmon(c, selmon, 0);
		}
	}

	wlr_log(WLR_ERROR, "[HOTPLUG] closemon: %s selmon=%s nclients=%d",
		m->wlr_output->name,
		selmon ? selmon->wlr_output->name : "NULL",
		nclients);

	focus_restore(selmon);
	printstatus();
}

void
commitlayersurfacenotify(struct wl_listener *listener, void *data)
{
	LayerSurface *l = wl_container_of(listener, l, surface_commit);
	struct wlr_layer_surface_v1 *layer_surface = l->layer_surface;
	struct wlr_scene_tree *scene_layer = layers[layermap[layer_surface->current.layer]];
	struct wlr_layer_surface_v1_state old_state;
	int was_mapped;

	if (l->layer_surface->initial_commit) {
		client_set_scale(layer_surface->surface, l->mon->wlr_output->scale);

		/* Temporarily set the layer's current state to pending
		 * so that we can easily arrange it */
		old_state = l->layer_surface->current;
		l->layer_surface->current = l->layer_surface->pending;
		arrangelayers(l->mon);
		l->layer_surface->current = old_state;
		return;
	}

	if (layer_surface->current.committed == 0 && l->mapped == layer_surface->surface->mapped)
		return;

	was_mapped = l->mapped;
	l->mapped = layer_surface->surface->mapped;

	/* If surface just mapped, create Lua object and emit request::manage */
	if (!was_mapped && l->mapped && !l->lua_object && globalconf_L) {
		lua_State *L = globalconf_get_lua_State();
		layer_surface_t *ls = layer_surface_manage(L, l);
		/* Note: luaA_object_ref inside layer_surface_manage already pops the object */
		layer_surface_emit_manage(ls, "new");
	}

	if (scene_layer != l->scene->node.parent) {
		wlr_scene_node_reparent(&l->scene->node, scene_layer);
		wl_list_remove(&l->link);
		wl_list_insert(&l->mon->layers[layer_surface->current.layer], &l->link);
		wlr_scene_node_reparent(&l->popups->node, (layer_surface->current.layer
				< ZWLR_LAYER_SHELL_V1_LAYER_TOP ? layers[LyrTop] : scene_layer));
	}

	/* A layer surface that drops keyboard interactivity loses keyboard
	 * focus, e.g., lan-mouse when it releases its capture. Otherwise a
	 * stale has_keyboard_focus keeps focus from being granted again. */
	if ((layer_surface->current.committed & WLR_LAYER_SURFACE_V1_STATE_KEYBOARD_INTERACTIVITY)
			&& layer_surface->current.keyboard_interactive
				== ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE) {
		if (l->lua_object && l->lua_object->has_keyboard_focus && globalconf_L) {
			lua_State *Ls = globalconf_get_lua_State();
			l->lua_object->has_keyboard_focus = false;
			luaA_object_push(Ls, l->lua_object);
			luaA_object_emit_signal(Ls, -1, "property::has_keyboard_focus", 0);
			lua_pop(Ls, 1);
		}
		layer_surface_revoke_keyboard(l);
	}

	arrangelayers(l->mon);

	/* When a layer surface maps, re-evaluate pointer focus so that
	 * wl_pointer.enter is delivered if the cursor is already over it.
	 * Without this, hover doesn't work until the user moves the mouse.
	 * Similar to sway's cursor_rebase_all() in handle_map(), but uses
	 * motionnotify(0,...) which re-runs xytonode() + pointerfocus()
	 * without emitting Lua mouse signals (those are gated on time != 0).
	 * Skip when exclusive_focus is active to avoid disrupting grabs. */
	if (!was_mapped && l->mapped && !exclusive_focus)
		motionnotify(0, NULL, 0, 0, 0, 0);

	/* Emit property change signals for Lua (matches AwesomeWM pattern) */
	if (l->lua_object && globalconf_L && layer_surface->current.committed) {
		lua_State *L = globalconf_get_lua_State();
		uint32_t committed = layer_surface->current.committed;

		luaA_object_push(L, l->lua_object);

		if (committed & WLR_LAYER_SURFACE_V1_STATE_LAYER)
			luaA_object_emit_signal(L, -1, "property::layer", 0);
		if (committed & WLR_LAYER_SURFACE_V1_STATE_ANCHOR)
			luaA_object_emit_signal(L, -1, "property::anchor", 0);
		if (committed & WLR_LAYER_SURFACE_V1_STATE_EXCLUSIVE_ZONE)
			luaA_object_emit_signal(L, -1, "property::exclusive_zone", 0);
		if (committed & WLR_LAYER_SURFACE_V1_STATE_KEYBOARD_INTERACTIVITY)
			luaA_object_emit_signal(L, -1, "property::keyboard_interactive", 0);
		if (committed & WLR_LAYER_SURFACE_V1_STATE_MARGIN)
			luaA_object_emit_signal(L, -1, "property::margin", 0);

		lua_pop(L, 1);
	}
}

/* Handle initial XDG commit - sets scale, capabilities, size.
 * This listener is registered in createnotify before wlr_scene_xdg_surface_create. */
void
initialcommitnotify(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, initial_commit);
	Monitor *m;

	/* The commit that unmapped this client's toplevel with a null buffer.
	 * wlroots keeps the toplevel, reset to one never configured, and
	 * client_unmanage() left this client invalid: a new client takes the
	 * toplevel as createnotify() does, so its next initial commit is
	 * configured and its next map managed. A client unmanaged from Lua keeps
	 * its surface mapped and is left alone. */
	if (!c->surface.xdg && !((struct wlr_surface *)data)->mapped) {
		struct wlr_xdg_toplevel_decoration_v1 *deco = c->decoration;

		client_remove_all_listeners(c);
		createnotify(NULL, wlr_xdg_toplevel_try_from_wlr_surface(data));
		if (deco)
			createdecoration(NULL, deco);
		luaA_object_unref(globalconf_get_lua_State(), c);
		return;
	}
	if (!c->surface.xdg || !c->surface.xdg->initial_commit)
		return;

	/* Get the monitor this client will be rendered on for initial scale setting.
	 * Final monitor/tags will be determined by Lua rules in mapnotify(). */
	m = c->mon ? c->mon : selmon;
	if (m) {
		client_set_scale(client_surface(c), m->wlr_output->scale);
	}

	wlr_xdg_toplevel_set_wm_capabilities(c->surface.xdg->toplevel,
			WLR_XDG_TOPLEVEL_WM_CAPABILITIES_FULLSCREEN);
	if (c->decoration)
		requestdecorationmode(&c->set_decoration_mode, c->decoration);
	/* Send bounds hint so clients know the available space, but let them
	 * choose their own initial size with set_size(0, 0). Sending workarea
	 * as set_size caused clients opened in floating layout to fill the
	 * entire screen because floating.arrange() is a no-op. The bounds
	 * hint is sufficient for Firefox's tiling geometry fix (#321). */
	if (m && !client_is_unmanaged(c)) {
		wlr_xdg_toplevel_set_bounds(c->surface.xdg->toplevel,
			m->w.width, m->w.height);
	}
	wlr_xdg_toplevel_set_size(c->surface.xdg->toplevel, 0, 0);
}

/* Handle subsequent XDG commits - resizing and opacity.
 * This listener is registered in mapnotify AFTER wlr_scene_xdg_surface_create
 * so it fires AFTER wlroots' internal surface_reconfigure() which resets opacity. */
void
commitnotify(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, commit);

	/* Skip initial commit - handled by initialcommitnotify */
	if (c->surface.xdg->initial_commit)
		return;

	/* Only call resize() for floating or fullscreen clients.
	 * Tiled clients have their geometry managed by the Lua layout engine,
	 * which may intentionally position clients offscreen (e.g. carousel
	 * layout). resize() calls applybounds() which would clamp offscreen
	 * clients back to the monitor workarea. For tiled clients, call
	 * apply_geometry_to_wlroots() directly to update clip, borders, scene
	 * position, and re-send the configure event without clamping. */
	if (some_client_get_floating(c) || c->fullscreen) {
		resize(c, c->geometry, (some_client_get_floating(c) && !c->fullscreen));
	} else {
		/* Send toplevel bounds so wlroots schedules a configure that
		 * carries the pending size. Without this, slow-to-resize clients
		 * (e.g. Ghostty) may never get a re-configure after a screen
		 * change because client_set_size() is gated by !c->resize. */
		client_set_bounds(c, c->geometry.width, c->geometry.height);
		apply_geometry_to_wlroots(c);
	}

	/* mark a pending resize as completed */
	if (c->resize) {
		if (c->resize <= c->surface.xdg->current.configure_serial) {
			c->resize = 0;
		}
	}

	/* Re-apply opacity after wlroots' surface_reconfigure() resets it to 1.0.
	 * Our listener fires after wlroots' because we registered it after
	 * wlr_scene_xdg_surface_create() in mapnotify(). */
	if (c->opacity >= 0)
		client_apply_opacity_to_scene(c, (float)c->opacity);
}

/* Unconstrain popup using proper scene node coordinates (River pattern) */
void
popup_unconstrain(Popup *p)
{
	LayerSurface *l = NULL;
	Client *c = NULL;
	struct wlr_box box;
	int root_lx, root_ly;
	int type;

	if (!p->root)
		return;

	type = toplevel_from_wlr_surface(p->popup->base->surface, &c, &l);
	if (type < 0)
		return;

	/* Get the output box */
	if (type == LayerShell) {
		if (!l || !l->mon)
			return;
		box = l->mon->m;
	} else {
		if (!c || !c->mon)
			return;
		box = c->mon->w;
	}

	/* Get global coordinates of the popup root scene tree */
	if (!wlr_scene_node_coords(&p->root->node, &root_lx, &root_ly))
		return;

	/* Convert output box to popup-relative coordinates */
	box.x -= root_lx;
	box.y -= root_ly;

	wlr_xdg_popup_unconstrain_from_box(p->popup, &box);
}

void
repositionpopup(struct wl_listener *listener, void *data)
{
	Popup *p = wl_container_of(listener, p, reposition);
	popup_unconstrain(p);
}

void
destroypopup(struct wl_listener *listener, void *data)
{
	Popup *p = wl_container_of(listener, p, destroy);
	wl_list_remove(&p->commit.link);
	wl_list_remove(&p->reposition.link);
	wl_list_remove(&p->destroy.link);
	free(p);
}

void
commitpopup(struct wl_listener *listener, void *data)
{
	Popup *p = wl_container_of(listener, p, commit);
	LayerSurface *l = NULL;
	Client *c = NULL;
	int type;

	if (!p->popup->base->initial_commit)
		return;

	type = toplevel_from_wlr_surface(p->popup->base->surface, &c, &l);
	if (!p->popup->parent || type < 0)
		return;

	/* Create scene surface for popup */
	p->popup->base->surface->data = wlr_scene_xdg_surface_create(
			p->popup->parent->data, p->popup->base);

	if ((l && !l->mon) || (c && !c->mon)) {
		wlr_xdg_popup_destroy(p->popup);
		return;
	}

	/* Set root scene tree for coordinate calculation */
	p->root = (type == LayerShell) ? l->popups : c->popups;

	/* Apply initial constraint */
	popup_unconstrain(p);
}

void
createdecoration(struct wl_listener *listener, void *data)
{
	struct wlr_xdg_toplevel_decoration_v1 *deco = data;
	Client *c = deco->toplevel->base->data;
	c->decoration = deco;

	LISTEN(&deco->events.request_mode, &c->set_decoration_mode, requestdecorationmode);
	LISTEN(&deco->events.destroy, &c->destroy_decoration, destroydecoration);

	requestdecorationmode(&c->set_decoration_mode, deco);
}

void
createidleinhibitor(struct wl_listener *listener, void *data)
{
	struct wlr_idle_inhibitor_v1 *idle_inhibitor = data;
	LISTEN_STATIC(&idle_inhibitor->events.destroy, destroyidleinhibitor);

	some_recompute_idle_inhibit();
}

void
createkeyboard(struct wlr_keyboard *keyboard)
{
	/* Set the keymap to match the group keymap */
	wlr_keyboard_set_keymap(keyboard, kb_group->wlr_group->keyboard.keymap);

	/* Add the new keyboard to the group */
	wlr_keyboard_group_add_keyboard(kb_group->wlr_group, keyboard);
}

KeyboardGroup *
createkeyboardgroup(void)
{
	KeyboardGroup *group = ecalloc(1, sizeof(*group));
	struct xkb_context *context;
	struct xkb_keymap *keymap;
	struct xkb_rule_names rules;

	group->wlr_group = wlr_keyboard_group_create();
	group->wlr_group->data = group;

	/* Prepare an XKB keymap and assign it to the keyboard group. */
	context = xkb_context_new(XKB_CONTEXT_NO_FLAGS);

	/* Build XKB rules from globalconf (set via Lua or defaults) */
	rules.layout = globalconf.keyboard.xkb_layout;
	rules.variant = globalconf.keyboard.xkb_variant;
	rules.options = globalconf.keyboard.xkb_options;
	rules.rules = globalconf.keyboard.xkb_rules;
	rules.model = globalconf.keyboard.xkb_model;

	if (!(keymap = xkb_keymap_new_from_names(context, &rules,
				XKB_KEYMAP_COMPILE_NO_FLAGS)))
		die("failed to compile keymap");

	wlr_keyboard_set_keymap(&group->wlr_group->keyboard, keymap);
	xkb_keymap_unref(keymap);
	xkb_context_unref(context);

	wlr_keyboard_set_repeat_info(&group->wlr_group->keyboard,
		globalconf.keyboard.repeat_rate, globalconf.keyboard.repeat_delay);

	/* Set up listeners for keyboard events */
	LISTEN(&group->wlr_group->keyboard.events.key, &group->key, keypress);
	LISTEN(&group->wlr_group->keyboard.events.modifiers, &group->modifiers, keypressmod);

	group->key_repeat_source = wl_event_loop_add_timer(event_loop, keyrepeat, group);
	wl_list_insert(&keyboard_groups, &group->link);

	/* A seat can only have one keyboard, but this is a limitation of the
	 * Wayland protocol - not wlroots. We assign all connected keyboards to the
	 * same wlr_keyboard_group, which provides a single wlr_keyboard interface for
	 * all of them. Set this combined wlr_keyboard as the seat keyboard.
	 */
	wlr_seat_set_keyboard(seat, &group->wlr_group->keyboard);
	return group;
}

void
createlayersurface(struct wl_listener *listener, void *data)
{
	struct wlr_layer_surface_v1 *layer_surface = data;
	LayerSurface *l;
	struct wlr_surface *surface = layer_surface->surface;
	struct wlr_scene_tree *scene_layer = layers[layermap[layer_surface->pending.layer]];

	if (!layer_surface->output
			&& !(layer_surface->output = selmon ? selmon->wlr_output : NULL)) {
		wlr_layer_surface_v1_destroy(layer_surface);
		return;
	}

	l = layer_surface->data = ecalloc(1, sizeof(*l));
	l->type = LayerShell;
	LISTEN(&surface->events.unmap, &l->unmap, unmaplayersurfacenotify);
	LISTEN(&layer_surface->events.destroy, &l->destroy, destroylayersurfacenotify);

	l->layer_surface = layer_surface;
	l->mon = layer_surface->output->data;
	l->scene_layer = wlr_scene_layer_surface_v1_create(scene_layer, layer_surface);
	/* Register commit listener AFTER wlr_scene_layer_surface_v1_create() so our
	 * listener fires AFTER wlroots' internal scene commit handler. This lets
	 * the scene graph reflect the new buffer before the commit handler calls
	 * motionnotify(0, ...) to re-evaluate pointer focus on map. */
	LISTEN(&surface->events.commit, &l->surface_commit, commitlayersurfacenotify);
	l->scene = l->scene_layer->tree;
	l->popups = surface->data = wlr_scene_tree_create(layer_surface->current.layer
			< ZWLR_LAYER_SHELL_V1_LAYER_TOP ? layers[LyrTop] : scene_layer);
	l->scene->node.data = l->popups->node.data = l;

	wl_list_insert(&l->mon->layers[layer_surface->pending.layer],&l->link);
	wlr_surface_send_enter(surface, layer_surface->output);
}

void
createlocksurface(struct wl_listener *listener, void *data)
{
	SessionLock *lock = wl_container_of(listener, lock, new_surface);
	struct wlr_session_lock_surface_v1 *lock_surface = data;
	Monitor *m = lock_surface->output->data;
	struct wlr_scene_tree *scene_tree = lock_surface->surface->data
			= wlr_scene_subsurface_tree_create(lock->scene, lock_surface->surface);
	m->lock_surface = lock_surface;

	wlr_scene_node_set_position(&scene_tree->node, m->m.x, m->m.y);
	wlr_session_lock_surface_v1_configure(lock_surface, m->m.width, m->m.height);

	LISTEN(&lock_surface->events.destroy, &m->destroy_lock_surface, destroylocksurface);

	if (m == selmon)
		client_notify_enter(lock_surface->surface, wlr_seat_get_keyboard(seat));
}

void
createmon(struct wl_listener *listener, void *data)
{
	/* This event is raised by the backend when a new output (aka a display or
	 * monitor) becomes available. */
	struct wlr_output *wlr_output = data;
	size_t i;
	struct wlr_output_state state;
	Monitor *m;

	if (wlr_output->data) {
		wlr_log(WLR_ERROR, "[HOTPLUG] createmon duplicate ignored: %s already has monitor data",
			wlr_output->name);
		return;
	}

	if (wlr_output_layout_get(output_layout, wlr_output)) {
		wlr_log(WLR_ERROR, "[HOTPLUG] createmon duplicate ignored: %s already in layout",
			wlr_output->name);
		return;
	}

	if (!wlr_output_init_render(wlr_output, alloc, drw))
		return;

	/* If we're nested under another Wayland compositor with shortcut
	 * inhibitor support, request inhibition on this output's outer
	 * surface so the host stops eating Mod4 combos. */
	nested_inhibitor_attach_output(wlr_output);

	wlr_log(WLR_ERROR, "[HOTPLUG] createmon: %s enabled=%d mons=%d",
		wlr_output->name, wlr_output->enabled, wl_list_length(&mons));

	m = wlr_output->data = ecalloc(1, sizeof(*m));
	m->wlr_output = wlr_output;

	for (i = 0; i < LENGTH(m->layers); i++)
		wl_list_init(&m->layers[i]);

	wlr_output_state_init(&state);
	/* Apply safe defaults for monitor configuration (AwesomeWM pattern).
	 * Scale, transform, and position can be overridden from Lua via screen properties.
	 * Position is auto-configured by wlr_output_layout_add_auto() below. */
	m->m.x = -1;  /* Auto-position */
	m->m.y = -1;  /* Auto-position */
	/* mfact/nmaster are per-tag properties, set in Lua */
	/* Layouts are set from Lua, not C */
	wlr_output_state_set_scale(&state, 1.0);  /* Default 1:1 scale */
	wlr_output_state_set_transform(&state, WL_OUTPUT_TRANSFORM_NORMAL);  /* No rotation */

	/* The mode is a tuple of (width, height, refresh rate), and each
	 * monitor supports only a specific set of modes. We just pick the
	 * monitor's preferred mode; a more sophisticated compositor would let
	 * the user configure it. */
	wlr_output_state_set_mode(&state, wlr_output_preferred_mode(wlr_output));

	/* Set up event listeners */
	LISTEN(&wlr_output->events.frame, &m->frame, rendermon);
	LISTEN(&wlr_output->events.destroy, &m->destroy, cleanupmon);
	LISTEN(&wlr_output->events.request_state, &m->request_state, requestmonstate);

	wlr_output_state_set_enabled(&state, 1);
	if (!wlr_output_commit_state(wlr_output, &state)) {
		wlr_log(WLR_ERROR, "[HOTPLUG] createmon: %s commit FAILED, aborting",
			wlr_output->name);
		wlr_output_state_finish(&state);
		wl_list_remove(&m->frame.link);
		wl_list_remove(&m->destroy.link);
		wl_list_remove(&m->request_state.link);
		wlr_output->data = NULL;
		free(m);
		return;
	}
	wlr_output_state_finish(&state);

	wl_list_insert(&mons, &m->link);
	printstatus();

	/* Create output Lua object (persists from connect to disconnect).
	 * Signal emission is deferred to updatemons() so that o.screen is
	 * available in "added" handlers — eliminates a timing footgun. */
	if (globalconf_L) {
		m->output = luaA_output_new(globalconf_L, m);
		if (m->output) {
			lua_pop(globalconf_L, 1);  /* Pop userdata (tracked in output.c) */
			m->needs_output_added = 1;
		}
	}

	/* The xdg-protocol specifies:
	 *
	 * If the fullscreened surface is not opaque, the compositor must make
	 * sure that other screen content not part of the same surface tree (made
	 * up of subsurfaces, popups or similarly coupled surfaces) are not
	 * visible below the fullscreened surface.
	 *
	 */
	/* updatemons() will resize and set correct position */
	m->fullscreen_bg = wlr_scene_rect_create(layers[LyrFS], 0, 0, globalconf.appearance.fullscreen_bg);
	wlr_scene_node_set_enabled(&m->fullscreen_bg->node, 0);

	/* Adds this to the output layout in the order it was configured.
	 *
	 * The output layout utility automatically adds a wl_output global to the
	 * display, which Wayland clients can see to find out information about the
	 * output (such as DPI, scale factor, manufacturer, etc).
	 */
	m->scene_output = wlr_scene_output_create(scene, wlr_output);

	/* Create screen object BEFORE adding to layout.
	 * wlr_output_layout_add_auto() triggers updatemons() SYNCHRONOUSLY
	 * via layout::change signal. needs_screen_added must be set before
	 * that, so updatemons() can emit screen_added with correct geometry. */
	if (globalconf_L) {
		Monitor *tmp;
		int screen_index;
		screen_t *screen;

		screen_index = 1;

		/* Calculate screen index by counting existing monitors */
		wl_list_for_each(tmp, &mons, link) {
			if (tmp != m)
				screen_index++;
		}

		/* Create screen object (leaves it on Lua stack) */
		screen = luaA_screen_new(globalconf_L, m, screen_index);
		if (screen) {
			/* Pop the screen userdata from stack (it's tracked in screen.c globals) */
			lua_pop(globalconf_L, 1);

			/* If startup is complete, this is a hotplugged monitor.
			 * Set flag so updatemons() emits screen_added AFTER geometry
			 * is set but BEFORE orphaned clients are assigned.
			 * This ensures Lua tags/wibar exist when clients arrive. */
			if (luaA_screen_scanned_done()) {
				m->needs_screen_added = 1;
			}
		}
	}

	/* Add to output layout — triggers updatemons() synchronously.
	 * updatemons() will: set geometry → emit screen_added → assign orphans */
	if (m->m.x == -1 && m->m.y == -1)
		wlr_output_layout_add_auto(output_layout, wlr_output);
	else
		wlr_output_layout_add(output_layout, wlr_output, m->m.x, m->m.y);
}

void
createnotify(struct wl_listener *listener, void *data)
{
	/* This event is raised when a client creates a new toplevel (application window).
	 *
	 * This function follows AwesomeWM's client_manage() pattern (first half):
	 * 1. Create Lua client object with client_new(L)
	 * 2. Link to protocol surface (Wayland XDG shell vs X11 window)
	 * 3. Register protocol event listeners
	 * 4. Add client to global clients array
	 * 5. Emit client::list signal
	 * 6. DO NOT emit manage signal yet - that happens in mapnotify()
	 */
	struct wlr_xdg_toplevel *toplevel = data;
	Client *c = NULL;
	lua_State *L;

	L = globalconf_get_lua_State();

	/* Create Lua client object (matches AwesomeWM client_manage line 2138) */
	c = client_new(L);
	/* client_new() leaves the client on the Lua stack at index -1 */

	/* Assign unique client ID (Sway-style incrementing counter) */
	c->id = next_client_id++;

	/* Initialize opacity to -1 (unset) so commitnotify doesn't apply 0% opacity.
	 * -1 means "use default" (fully opaque). 0 would mean fully transparent. */
	c->opacity = -1;

	/* Link to Wayland surface (adapts X11 window linkage to Wayland) */
	toplevel->base->data = c;
	c->surface.xdg = toplevel->base;
	c->client_type = XDGShell;
	c->bw = get_border_width();

	/* Register Wayland event listeners (adapts X11 event masks to Wayland signals)
	 * Note: The main commit listener is registered in mapnotify() AFTER wlr_scene_xdg_surface_create()
	 * so our listener fires AFTER wlroots' internal surface_reconfigure() which resets opacity.
	 * We use a separate listener for the initial commit to handle pre-map setup. */
	LISTEN(&toplevel->base->surface->events.commit, &c->initial_commit, initialcommitnotify);
	LISTEN(&toplevel->base->surface->events.map, &c->map, mapnotify);
	LISTEN(&toplevel->base->surface->events.unmap, &c->unmap, unmapnotify);
	LISTEN(&toplevel->events.destroy, &c->destroy, destroynotify);
	LISTEN(&toplevel->events.request_fullscreen, &c->request_fullscreen, fullscreennotify);
	LISTEN(&toplevel->events.request_maximize, &c->maximize, maximizenotify);
	LISTEN(&toplevel->events.set_title, &c->set_title, updatetitle);

	/* Note: property_register_wayland_listeners() is called in mapnotify() after
	 * the client is fully registered in Lua. Calling it here would fail because
	 * luaA_object_push() can't find the client reference yet. */

	/* Add to global clients array (matches AwesomeWM client_manage line 2202)
	 * Duplicate client on stack, then take a reference for the array */
	lua_pushvalue(L, -1);
	client_array_push(&globalconf.clients, luaA_object_ref(L, -1));

	/* Add to stack (matches AwesomeWM client_manage) */
	stack_client_push(c);

	/* Emit client::list signal (matches AwesomeWM line 2266) */
	luaA_class_emit_signal(L, &client_class, "list", 0);

	/* Keep client on Lua stack - it will be used by mapnotify() later
	 * DO NOT emit manage signal here - AwesomeWM emits it at end of client_manage,
	 * which corresponds to our mapnotify() event (when the window is actually mapped) */
	lua_pop(L, 1);
}

/* Determine device type string for input rule matching */
static const char *
get_input_device_type(struct wlr_input_device *base) {
	switch (base->type) {
	case WLR_INPUT_DEVICE_KEYBOARD:
		return "keyboard";
	case WLR_INPUT_DEVICE_POINTER:
		struct libinput_device *libinput_dev =
			wlr_libinput_get_device_handle(base);
		return libinput_device_config_tap_get_finger_count(libinput_dev) > 0
			? "touchpad" : "pointer";
	case WLR_INPUT_DEVICE_TOUCH:
		return "touch";
	case WLR_INPUT_DEVICE_TABLET:
		return "tablet";
	case WLR_INPUT_DEVICE_TABLET_PAD:
		return "tablet-pad";
	case WLR_INPUT_DEVICE_SWITCH:
		return "switch";
	default:
		return NULL;
	}
}

static const char *
tablet_tool_type_to_rule_type(enum wlr_tablet_tool_type type)
{
	switch (type) {
	case WLR_TABLET_TOOL_TYPE_PEN:
		return "tablet-tool-pen";
	case WLR_TABLET_TOOL_TYPE_ERASER:
		return "tablet-tool-eraser";
	case WLR_TABLET_TOOL_TYPE_BRUSH:
		return "tablet-tool-brush";
	case WLR_TABLET_TOOL_TYPE_PENCIL:
		return "tablet-tool-pencil";
	case WLR_TABLET_TOOL_TYPE_AIRBRUSH:
		return "tablet-tool-airbrush";
	case WLR_TABLET_TOOL_TYPE_MOUSE:
		return "tablet-tool-mouse";
	case WLR_TABLET_TOOL_TYPE_LENS:
		return "tablet-tool-lens";
	case WLR_TABLET_TOOL_TYPE_TOTEM:
		return "tablet-tool-totem";
	default:
		return NULL;
	}
}

/* A rule's `type` can match on either of two independent axes: the device
 * class (`primary`, e.g. "tablet") or, for tablets, which tool triggered
 * the current event (`secondary`, e.g. "tablet-tool-pen"). Plain pointer/
 * touchpad devices only have a `primary` axis, while tablets pass both, since
 * `primary` is always the constant "tablet" while `secondary` varies per event
 * (see resolve_tablet_settings()) - so `{type="tablet"}` matches any tool on
 * any tablet, `{type="tablet-tool-pen"}` matches a pen on any tablet, and both
 * can be combined with `name` (always the tablet's own name, never the tool's)
 * to narrow to one device. */
static bool
input_rule_type_matches(const char *rule_type, const char *primary, const char *secondary)
{
	if (!rule_type)
		return true;

	if (primary && strcmp(rule_type, primary) == 0)
		return true;

	if (secondary && strcmp(rule_type, secondary) == 0)
		return true;

	/* tablet-tool is a wildcard for any concrete tablet-tool-* type. */
	if (secondary && strcmp(rule_type, "tablet-tool") == 0
			&& strncmp(secondary, "tablet-tool-", strlen("tablet-tool-")) == 0)
		return true;

	return false;
}

/* Resolve effective input settings by overlaying matching rules on top of
 * global defaults. String fields in the result are borrowed pointers
 * (not owned), so the caller must not free them. */
static void
resolve_input_settings_for_types(const char *type_primary,
		const char *type_secondary, const char *dev_name,
		struct InputSettings *out)
{
	/* Start with global defaults */
	*out = globalconf.input;

	for (int i = 0; i < globalconf.input_rules_count; i++) {
		struct InputRule *rule = &globalconf.input_rules[i];

		if (!input_rule_type_matches(rule->type, type_primary, type_secondary))
			continue;
		/* Check name match (substring) */
		if (rule->name && (!dev_name || !strstr(dev_name, rule->name)))
			continue;

		/* Overlay properties from this rule (-2 = not set, skip) */
		struct InputSettings *p = &rule->properties;
		if (p->tap_to_click != -2) out->tap_to_click = p->tap_to_click;
		if (p->tap_and_drag != -2) out->tap_and_drag = p->tap_and_drag;
		if (p->drag_lock != -2) out->drag_lock = p->drag_lock;
		if (p->tap_3fg_drag != -2) out->tap_3fg_drag = p->tap_3fg_drag;
		if (p->natural_scrolling != -2) out->natural_scrolling = p->natural_scrolling;
		if (p->disable_while_typing != -2) out->disable_while_typing = p->disable_while_typing;
		if (p->dwtp != -2) out->dwtp = p->dwtp;
		if (p->left_handed != -2) out->left_handed = p->left_handed;
		if (p->middle_button_emulation != -2) out->middle_button_emulation = p->middle_button_emulation;
		if (p->scroll_button != -2) out->scroll_button = p->scroll_button;
		if (p->scroll_button_lock != -2) out->scroll_button_lock = p->scroll_button_lock;
		if (p->emulate_pointer != -2) out->emulate_pointer = p->emulate_pointer;
		if (p->scroll_method) out->scroll_method = p->scroll_method;
		if (p->click_method) out->click_method = p->click_method;
		if (p->clickfinger_button_map) out->clickfinger_button_map = p->clickfinger_button_map;
		if (p->send_events_mode) out->send_events_mode = p->send_events_mode;
		if (p->accel_profile) out->accel_profile = p->accel_profile;
		if (p->tap_button_map) out->tap_button_map = p->tap_button_map;
		if (p->accel_speed_set) {
			out->accel_speed = p->accel_speed;
			out->accel_speed_set = true;
		}
		if (p->tool_mode) out->tool_mode = p->tool_mode;
		if (p->map_to_output_count) {
			out->map_to_output_list = p->map_to_output_list;
			out->map_to_output_count = p->map_to_output_count;
		}
		if (p->map_from_region_set) {
			out->map_from_region_set = true;
			out->map_from_region_x1 = p->map_from_region_x1;
			out->map_from_region_y1 = p->map_from_region_y1;
			out->map_from_region_x2 = p->map_from_region_x2;
			out->map_from_region_y2 = p->map_from_region_y2;
		}
		if (p->map_to_region_set) {
			out->map_to_region_set = true;
			out->map_to_region_x1 = p->map_to_region_x1;
			out->map_to_region_y1 = p->map_to_region_y1;
			out->map_to_region_x2 = p->map_to_region_x2;
			out->map_to_region_y2 = p->map_to_region_y2;
		}
	}
}
/* Find the single enabled output, if there is exactly one. Used as a
 * zero-config default so an unconfigured tablet/touch device maps onto
 * the one screen that exists instead of spanning the whole layout. Once
 * a second output is enabled this no longer applies and callers fall
 * back to whole-layout mapping unless an explicit map_to_output rule is
 * set. */
static Monitor *
single_enabled_monitor(void)
{
	Monitor *m, *found = NULL;

	wl_list_for_each(m, &mons, link) {
		if (!m->wlr_output || !m->wlr_output->enabled)
			continue;
		if (found)
			return NULL; /* more than one enabled output */
		found = m;
	}

	return found;
}

/* Map already-normalized [0,1] device-space coordinates (tx,ty) into layout
 * coordinates, honoring map_to_region / map_to_output / the single-enabled-
 * output default. Shared by tablet and touch - tablet additionally crops
 * via map_from_region before calling this (see tablet_map_coords() below);
 * touch calls this directly since map_from_region doesn't apply to it.
 * Returns true if an explicit output mapping was successfully applied. */
static bool
input_map_coords(const struct InputSettings *s, double tx, double ty,
		double *out_lx, double *out_ly)
{
	struct wlr_box box = {0};
	Monitor *target = NULL;

	/* An explicit target region takes precedence over map_to_output
	 * (mirrors sway's mutually-exclusive output/region mapping). */
	if (s->map_to_region_set) {
		double w = s->map_to_region_x2 - s->map_to_region_x1;
		double h = s->map_to_region_y2 - s->map_to_region_y1;

		if (fabs(w) < 1e-9 || fabs(h) < 1e-9) {
			wlr_log(WLR_ERROR,
				"[input-map] invalid map_to_region: (%f,%f)-(%f,%f), falling back to map_to_output",
				s->map_to_region_x1, s->map_to_region_y1,
				s->map_to_region_x2, s->map_to_region_y2);
		} else {
			*out_lx = s->map_to_region_x1 + tx * w;
			*out_ly = s->map_to_region_y1 + ty * h;
			return true;
		}
	}

	/* Map to a provided output monitor by identifying matching candidates
	 * provided in map_to_output setting. */
	for (int i = 0; i < s->map_to_output_count; i++) {
		const char *candidate = s->map_to_output_list[i];

		/* Map to entire layout, so stop mapping matching here. */
		if (strcmp(candidate, "*") == 0)
			break;

		target = some_monitor_by_name(candidate);
		if (target)
			break;

		wlr_log(WLR_INFO,
			"[input-map] output '%s' not found, trying next candidate",
			candidate);
	}

	/* Zero-config default: if nothing matched above and there's exactly
	 * one enabled output, use it instead of spanning the whole layout. */
	if (!target)
		target = single_enabled_monitor();

	/* Target output found. Map coordinates to it. */
	if (target) {
		*out_lx = target->m.x + tx * target->m.width;
		*out_ly = target->m.y + ty * target->m.height;
		return true;
	}

	wlr_output_layout_get_box(output_layout, NULL, &box);
	*out_lx = box.x + tx * box.width;
	*out_ly = box.y + ty * box.height;
	return false;
}

/* Normalize tablet tool coordinates and map them into layout coordinates.
 * map_from_region crops-then-stretches a sub-area of the tablet's native
 * surface across the whole target (see input_map_coords() above for why
 * this doesn't apply to touch), matching real sway: apply_mapping_from_region()
 * in sway/input/cursor.c is only ever called from handle_tablet_tool_position().
 * Returns true if an explicit output mapping was successfully applied. */
static bool
tablet_map_coords(const struct InputSettings *s, double in_x, double in_y,
		double *out_lx, double *out_ly)
{
	double tx = in_x;
	double ty = in_y;

	if (s->map_from_region_set) {
		double w = s->map_from_region_x2 - s->map_from_region_x1;
		double h = s->map_from_region_y2 - s->map_from_region_y1;

		if (fabs(w) < 1e-9 || fabs(h) < 1e-9) {
			wlr_log(WLR_ERROR,
				"[tablet-map] invalid map_from_region: (%f,%f)-(%f,%f), falling back to raw coords",
				s->map_from_region_x1, s->map_from_region_y1,
				s->map_from_region_x2, s->map_from_region_y2);
		} else {
			tx = (in_x - s->map_from_region_x1) / w;
			ty = (in_y - s->map_from_region_y1) / h;
			tx = fmax(0.0, fmin(1.0, tx));
			ty = fmax(0.0, fmin(1.0, ty));
		}
	}

	return input_map_coords(s, tx, ty, out_lx, out_ly);
}

/* Apply resolved input settings to an input device */
static void
apply_input_settings_to_device(struct wlr_input_device *base)
{
	struct InputSettings s;
	struct libinput_device *device;
	const char *dev_type = NULL;
	const char *dev_name = NULL;

	if (!wlr_input_device_is_libinput(base))
		return;

	dev_type = get_input_device_type(base);
	device = wlr_libinput_get_device_handle(base);
	dev_name = libinput_device_get_name(device);
	resolve_input_settings_for_types(dev_type, NULL, dev_name, &s);

	if (libinput_device_config_tap_get_finger_count(device)) {
		if (s.tap_to_click >= 0)
			libinput_device_config_tap_set_enabled(device, s.tap_to_click);
		if (s.tap_and_drag >= 0)
			libinput_device_config_tap_set_drag_enabled(device, s.tap_and_drag);
		if (s.drag_lock >= 0)
			libinput_device_config_tap_set_drag_lock_enabled(device, s.drag_lock);

		if (s.tap_button_map) {
			enum libinput_config_tap_button_map map = LIBINPUT_CONFIG_TAP_MAP_LRM;
			if (strcmp(s.tap_button_map, "lmr") == 0)
				map = LIBINPUT_CONFIG_TAP_MAP_LMR;
			libinput_device_config_tap_set_button_map(device, map);
		}
	}

	/* Three-finger drag (libinput 1.27+) */
#ifdef HAVE_LIBINPUT_3FG_DRAG
	if (libinput_device_config_3fg_drag_get_finger_count(device)) {
		if (s.tap_3fg_drag >= 0)
			libinput_device_config_3fg_drag_set_enabled(device,
				s.tap_3fg_drag ? LIBINPUT_CONFIG_3FG_DRAG_ENABLED_3FG
				               : LIBINPUT_CONFIG_3FG_DRAG_DISABLED);
	} else if (s.tap_3fg_drag > 0) {
		wlr_log(WLR_INFO, "Device '%s' does not support three-finger drag",
			libinput_device_get_name(device));
	}
#endif

	if (libinput_device_config_scroll_has_natural_scroll(device)
			&& s.natural_scrolling >= 0)
		libinput_device_config_scroll_set_natural_scroll_enabled(device,
			s.natural_scrolling);

	if (libinput_device_config_dwt_is_available(device)
			&& s.disable_while_typing >= 0)
		libinput_device_config_dwt_set_enabled(device,
			s.disable_while_typing);

	if (libinput_device_config_dwtp_is_available(device)
			&& s.dwtp >= 0)
		libinput_device_config_dwtp_set_enabled(device, s.dwtp);

	if (libinput_device_config_left_handed_is_available(device)
			&& s.left_handed >= 0)
		libinput_device_config_left_handed_set(device, s.left_handed);

	if (libinput_device_config_middle_emulation_is_available(device)
			&& s.middle_button_emulation >= 0)
		libinput_device_config_middle_emulation_set_enabled(device,
			s.middle_button_emulation);

	if (libinput_device_config_scroll_get_methods(device) != LIBINPUT_CONFIG_SCROLL_NO_SCROLL
			&& s.scroll_method) {
		enum libinput_config_scroll_method method = LIBINPUT_CONFIG_SCROLL_2FG;
		if (strcmp(s.scroll_method, "no_scroll") == 0)
			method = LIBINPUT_CONFIG_SCROLL_NO_SCROLL;
		else if (strcmp(s.scroll_method, "two_finger") == 0)
			method = LIBINPUT_CONFIG_SCROLL_2FG;
		else if (strcmp(s.scroll_method, "edge") == 0)
			method = LIBINPUT_CONFIG_SCROLL_EDGE;
		else if (strcmp(s.scroll_method, "button") == 0)
			method = LIBINPUT_CONFIG_SCROLL_ON_BUTTON_DOWN;
		libinput_device_config_scroll_set_method(device, method);
	}

	if (s.scroll_button > 0)
		libinput_device_config_scroll_set_button(device, s.scroll_button);

	if (s.scroll_button_lock >= 0)
		libinput_device_config_scroll_set_button_lock(device,
			s.scroll_button_lock ? LIBINPUT_CONFIG_SCROLL_BUTTON_LOCK_ENABLED
			                     : LIBINPUT_CONFIG_SCROLL_BUTTON_LOCK_DISABLED);

	if (libinput_device_config_click_get_methods(device) != LIBINPUT_CONFIG_CLICK_METHOD_NONE
			&& s.click_method) {
		enum libinput_config_click_method method = LIBINPUT_CONFIG_CLICK_METHOD_BUTTON_AREAS;
		if (strcmp(s.click_method, "none") == 0)
			method = LIBINPUT_CONFIG_CLICK_METHOD_NONE;
		else if (strcmp(s.click_method, "button_areas") == 0)
			method = LIBINPUT_CONFIG_CLICK_METHOD_BUTTON_AREAS;
		else if (strcmp(s.click_method, "clickfinger") == 0)
			method = LIBINPUT_CONFIG_CLICK_METHOD_CLICKFINGER;
		libinput_device_config_click_set_method(device, method);
	}

#ifdef LIBINPUT_CONFIG_CLICKFINGER_MAP_LRM
	if (s.clickfinger_button_map) {
		enum libinput_config_clickfinger_button_map map = LIBINPUT_CONFIG_CLICKFINGER_MAP_LRM;
		if (strcmp(s.clickfinger_button_map, "lmr") == 0)
			map = LIBINPUT_CONFIG_CLICKFINGER_MAP_LMR;
		libinput_device_config_click_set_clickfinger_button_map(device, map);
	}
#endif

	if (libinput_device_config_send_events_get_modes(device)
			&& s.send_events_mode) {
		uint32_t mode = LIBINPUT_CONFIG_SEND_EVENTS_ENABLED;
		if (strcmp(s.send_events_mode, "disabled") == 0)
			mode = LIBINPUT_CONFIG_SEND_EVENTS_DISABLED;
		else if (strcmp(s.send_events_mode, "disabled_on_external_mouse") == 0)
			mode = LIBINPUT_CONFIG_SEND_EVENTS_DISABLED_ON_EXTERNAL_MOUSE;
		libinput_device_config_send_events_set_mode(device, mode);
	}

	if (libinput_device_config_accel_is_available(device)) {
		if (s.accel_profile) {
			enum libinput_config_accel_profile profile = LIBINPUT_CONFIG_ACCEL_PROFILE_ADAPTIVE;
			if (strcmp(s.accel_profile, "flat") == 0)
				profile = LIBINPUT_CONFIG_ACCEL_PROFILE_FLAT;
			libinput_device_config_accel_set_profile(device, profile);
		}
		if (s.accel_speed_set)
			libinput_device_config_accel_set_speed(device, s.accel_speed);
	}
}

/* Apply input settings to all tracked libinput devices */
void
apply_input_settings_to_all_devices(void)
{
	TrackedPointer *tp;
	TrackedTouch *tc;
	TrackedTablet *tt;
	TrackedTabletPad *ttp;

	wl_list_for_each(tp, &tracked_pointers, link)
		apply_input_settings_to_device(&tp->pointer->base);

	wl_list_for_each(tc, &tracked_touches, link)
		apply_input_settings_to_device(&tc->touch->base);

	wl_list_for_each(tt, &tracked_tablets, link)
		apply_input_settings_to_device(&tt->tablet->base);

	wl_list_for_each(ttp, &tracked_tablet_pads, link)
		apply_input_settings_to_device(&ttp->pad->base);
}

/* primary is the constant "tablet" (see input_rule_type_matches()); only
 * secondary (the active tool's type) varies per call. */
static void
resolve_tablet_settings(struct wlr_tablet *tablet, struct wlr_tablet_tool *tool,
		struct InputSettings *out)
{
	const char *tool_type = tool ? tablet_tool_type_to_rule_type(tool->type) : NULL;
	const char *dev_name = tablet && tablet->base.name ? tablet->base.name : NULL;

	resolve_input_settings_for_types("tablet", tool_type, dev_name, out);

	/* Puck-style tools have no fixed position on the tablet surface, so
	 * absolute placement makes no sense for them; sway hardcodes this too
	 * (sway-input(5): "Mouse and lens tools ignore this setting and are
	 * always treated as relative") and doesn't let tool_mode rules override
	 * it, so match that here. */
	if (tool && (tool->type == WLR_TABLET_TOOL_TYPE_MOUSE
			|| tool->type == WLR_TABLET_TOOL_TYPE_LENS))
		out->tool_mode = "relative";
}

/* primary is the constant "touch"; touch devices have no secondary/tool
 * axis analogous to tablet tools. */
static void
resolve_touch_settings(struct wlr_touch *touch, struct InputSettings *out)
{
	const char *dev_name = touch && touch->base.name ? touch->base.name : NULL;

	resolve_input_settings_for_types("touch", NULL, dev_name, out);
}

static TrackedTablet *
find_tracked_tablet(struct wlr_tablet *tablet)
{
	TrackedTablet *tt;

	wl_list_for_each(tt, &tracked_tablets, link) {
		if (tt->tablet == tablet)
			return tt;
	}

	return NULL;
}

static TrackedTablet *
find_tracked_tablet_by_device(struct wlr_input_device *device)
{
	TrackedTablet *tt;

	if (!device || device->type != WLR_INPUT_DEVICE_TABLET)
		return NULL;

	wl_list_for_each(tt, &tracked_tablets, link) {
		if (&tt->tablet->base == device)
			return tt;
	}

	return NULL;
}

/* Tracks a tool regardless of tablet-v2 support: axis position caching
 * (tabletnotifyaxis()) needs this even when tablet_v2_mgr is unavailable. */
static TrackedTabletTool *
find_or_create_tracked_tablet_tool(struct wlr_tablet *tablet, struct wlr_tablet_tool *tool)
{
	TrackedTabletTool *ttt;

	if (!tool)
		return NULL;

	wl_list_for_each(ttt, &tracked_tablet_tools, link) {
		if (ttt->tool == tool) {
			if (tablet)
				ttt->tablet = tablet;
			return ttt;
		}
	}

	ttt = ecalloc(1, sizeof(*ttt));
	ttt->tool = tool;
	ttt->tablet = tablet;
	wl_list_insert(&tracked_tablet_tools, &ttt->link);
	LISTEN(&tool->events.destroy, &ttt->destroy, destroytrackedtablettool);

	return ttt;
}

static struct wlr_tablet_v2_tablet_tool *
get_or_create_tablet_v2_tool(struct wlr_tablet *tablet, struct wlr_tablet_tool *tool)
{
	TrackedTabletTool *ttt;

	if (!tablet_v2_mgr)
		return NULL;

	ttt = find_or_create_tracked_tablet_tool(tablet, tool);
	if (!ttt)
		return NULL;

	if (!ttt->tool_v2)
		ttt->tool_v2 = wlr_tablet_tool_create(tablet_v2_mgr, seat, tool);

	return ttt->tool_v2;
}

static TrackedTablet *
find_tracked_tablet_by_tool(struct wlr_tablet_tool *tool)
{
	TrackedTabletTool *ttt;

	if (!tool)
		return NULL;

	wl_list_for_each(ttt, &tracked_tablet_tools, link) {
		if (ttt->tool == tool)
			return find_tracked_tablet(ttt->tablet);
	}

	return NULL;
}

static TrackedTablet *
find_tracked_tablet_by_attach_payload(void *payload)
{
	TrackedTablet *tt;
	TrackedTablet *by_tool;

	if (!payload)
		return NULL;

	/* libinput backends usually provide a wlr_tablet_tool payload. */
	by_tool = find_tracked_tablet_by_tool((struct wlr_tablet_tool *)payload);
	if (by_tool)
		return by_tool;

	/* Wayland backend can provide a wlr_input_device payload for the tablet. */
	wl_list_for_each(tt, &tracked_tablets, link) {
		if (&tt->tablet->base == payload)
			return tt;
	}

	return NULL;
}

/* True if pad and tablet are libinput devices from the same physical
 * hardware (e.g. the pad and pen halves of a single Wacom tablet), per
 * libinput's device-group grouping. This is the authoritative way to pair
 * a pad with its tablet; unlike the attach_tablet event, it doesn't depend
 * on a backend actually emitting that signal. */
static bool
tablet_pad_shares_libinput_group(struct wlr_tablet_pad *pad, struct wlr_tablet *tablet)
{
	struct libinput_device *pad_dev, *tablet_dev;

	if (!pad || !tablet
			|| !wlr_input_device_is_libinput(&pad->base)
			|| !wlr_input_device_is_libinput(&tablet->base))
		return false;

	pad_dev = wlr_libinput_get_device_handle(&pad->base);
	tablet_dev = wlr_libinput_get_device_handle(&tablet->base);
	if (!pad_dev || !tablet_dev)
		return false;

	return libinput_device_get_device_group(pad_dev)
		== libinput_device_get_device_group(tablet_dev);
}

static void
tabletpad_clear_focus(TrackedTabletPad *tp)
{
	if (!tp->current_surface)
		return;

	wlr_tablet_v2_tablet_pad_notify_leave(tp->pad_v2, tp->current_surface);
	wl_list_remove(&tp->surface_destroy.link);
	wl_list_init(&tp->surface_destroy.link);
	tp->current_surface = NULL;
}

static void
tabletpad_attach_tablet(TrackedTabletPad *tp, struct wlr_tablet *tablet)
{
	if (tp->attached_tablet == tablet)
		return;

	tabletpad_clear_focus(tp);
	tp->attached_tablet = tablet;

	wlr_log(WLR_INFO,
		"[tablet-pad] attach device=%s mapped_tablet=%s",
		tp->pad && tp->pad->base.name ? tp->pad->base.name : "(unknown)",
		tablet && tablet->base.name ? tablet->base.name : "(unmapped)");
}

static void
tabletpad_set_focus_for_cursor(TrackedTabletPad *tp)
{
	TrackedTablet *tt;
	struct wlr_surface *surface = NULL;
	double sx = 0.0, sy = 0.0;

	if (!tp->pad_v2 || !tp->attached_tablet)
		return;

	tt = find_tracked_tablet(tp->attached_tablet);
	if (!tt || !tt->tablet_v2)
		return;

	xytonode(cursor->x, cursor->y, &surface, NULL, NULL, NULL, NULL, &sx, &sy);
	if (surface == tp->current_surface)
		return;

	tabletpad_clear_focus(tp);

	if (!surface || !wlr_surface_accepts_tablet_v2(surface, tt->tablet_v2))
		return;

	wlr_tablet_v2_tablet_pad_notify_enter(tp->pad_v2, tt->tablet_v2, surface);
	tp->current_surface = surface;
	tp->surface_destroy.notify = tabletpadnotifysurfacedestroy;
	wl_signal_add(&surface->events.destroy, &tp->surface_destroy);
}

static void
tabletpadnotifysurfacedestroy(struct wl_listener *listener, void *data)
{
	TrackedTabletPad *tp = wl_container_of(listener, tp, surface_destroy);

	(void)data;
	tabletpad_clear_focus(tp);
}

/* A client that never bound wl_touch (e.g. it only understands wl_pointer,
 * or - for XWayland - Xwayland itself handles touch internally and may or
 * may not forward a click) needs a synthesized click to be usable by touch
 * at all. Touch-aware clients (they bound wl_touch) are untouched: this
 * check is what keeps emulation from ever firing double input for them. */
static bool
touch_client_needs_pointer_emulation(struct wlr_surface *surface)
{
	struct wlr_seat_client *sc = wlr_seat_client_for_wl_client(seat,
		wl_resource_get_client(surface->resource));
	return !sc || wl_list_empty(&sc->touches);
}

/* Synthesizes an atomic left-click (press+release, no separate touch_id
 * tracking needed) via buttonpress() so Lua button-binding dispatch and
 * click-to-focus/raise run normally. Only for clients with no wl_touch
 * binding - touch-aware clients get real touch instead, see touchnotifydown(). */
static void
touch_emulate_click(struct wlr_touch *touch, double lx, double ly, uint32_t time_msec)
{
	struct wlr_pointer_button_event press = {0};
	struct wlr_pointer_button_event release = {0};

	motionnotify(time_msec, &touch->base, lx - cursor->x, ly - cursor->y,
		lx - cursor->x, ly - cursor->y);

	press.time_msec = time_msec;
	press.button = BTN_LEFT;
	press.state = WL_POINTER_BUTTON_STATE_PRESSED;
	buttonpress(NULL, &press);
	wlr_seat_pointer_notify_frame(seat);

	release.time_msec = time_msec;
	release.button = BTN_LEFT;
	release.state = WL_POINTER_BUTTON_STATE_RELEASED;
	buttonpress(NULL, &release);
	wlr_seat_pointer_notify_frame(seat);

	/* Real touch has no hover state; clear synthetic pointer focus so the
	 * tapped surface doesn't get stuck showing a hover highlight with no
	 * real mouse-leave ever following. */
	wlr_seat_pointer_notify_clear_focus(seat);
}

/* Whether some other surface already has an active touch point right now.
 * Gates focus-stealing in touchnotifydown(): touching a second, different
 * window while a touch is still down elsewhere (e.g. drawing on an
 * unfocused canvas on one screen while touch-scrolling a document on
 * another) must not disturb whichever window currently has focus.
 * Concurrent touches on the *same* surface (a two-finger gesture) don't
 * count as "elsewhere" and don't block focus. */
static bool
touch_point_active_elsewhere(struct wlr_surface *surface)
{
	struct wlr_touch_point *point;

	wl_list_for_each(point, &seat->touch_state.touch_points, link) {
		if (point->surface && point->surface != surface)
			return true;
	}
	return false;
}

/* Touch is inherently absolute and multi-point (keyed by touch_id), unlike
 * tablet tools it doesn't move a shared cursor position via motionnotify();
 * each point maps straight to layout coords and then surface-local coords. */
static void
touchnotifydown(struct wl_listener *listener, void *data)
{
	struct wlr_touch_down_event *event = data;
	struct InputSettings s;
	struct wlr_surface *surface = NULL;
	Client *c = NULL;
	double lx, ly, sx, sy;

	(void)listener;
	resolve_touch_settings(event->touch, &s);
	input_map_coords(&s, event->x, event->y, &lx, &ly);
	xytonode(lx, ly, &surface, &c, NULL, NULL, NULL, &sx, &sy);

	/* wlroots itself refuses to create a touch point (logged as an ERROR)
	 * for a client with no bound wl_touch resource, so only forward the
	 * raw event to clients that can actually use it. Everyone else gets
	 * an emulated click instead, if enabled. */
	if (surface && !touch_client_needs_pointer_emulation(surface)) {
		/* Touch-aware clients get real, raw touch - no synthetic
		 * wl_pointer click (see touch_emulate_click()'s comment for
		 * why). They still deserve focus/raise on a deliberate tap
		 * though, the same way a mouse click gets it: go through the
		 * same rc.lua button-binding dispatch buttonpress() uses,
		 * just without the final wl_pointer delivery to the client. */
		if (c && (!client_is_unmanaged(c) || client_wants_focus(c))
				&& !touch_point_active_elsewhere(surface)) {
			struct wlr_keyboard *keyboard = wlr_seat_get_keyboard(seat);
			uint32_t mods = keyboard ? wlr_keyboard_get_modifiers(keyboard) : 0;
			int rel_x = (int)lx - c->geometry.x;
			int rel_y = (int)ly - c->geometry.y;

			luaA_client_button_check(c, rel_x, rel_y, BTN_LEFT,
			                        CLEANMASK(mods), true);
		}
		wlr_seat_touch_notify_down(seat, surface, event->time_msec,
			event->touch_id, sx, sy);
	} else if (s.emulate_pointer)
		touch_emulate_click(event->touch, lx, ly, event->time_msec);
}

static void
touchnotifymotion(struct wl_listener *listener, void *data)
{
	struct wlr_touch_motion_event *event = data;
	struct InputSettings s;
	struct wlr_touch_point *point;
	struct wlr_surface *surface;
	Client *c = NULL;
	LayerSurface *l = NULL;
	double lx, ly, sx, sy;

	(void)listener;

	/* No point was ever created for this touch_id if the down event was
	 * emulated instead of forwarded (see touchnotifydown()) - skip, same
	 * guard touchnotifycancel() already uses, avoids another wlroots
	 * "unknown touch point" ERROR log. */
	point = wlr_seat_touch_get_point(seat, event->touch_id);
	if (!point)
		return;

	resolve_touch_settings(event->touch, &s);
	input_map_coords(&s, event->x, event->y, &lx, &ly);

	/* wlr_seat_touch_notify_motion() takes no surface argument - it always
	 * delivers to the client of the touch point's original down surface.
	 * Re-resolving the topmost surface under the finger here, the way the
	 * down handler does, would compute sx/sy relative to a different
	 * surface once the finger drags across a window boundary (wrong local
	 * coords delivered to the down surface's client), and would drop the
	 * event outright once the finger drags off any surface at all. Stay
	 * pinned to point->surface instead and project lx/ly onto its origin -
	 * mirrors how motionnotify() keeps a held mouse button pinned to its
	 * focused surface while the cursor roams elsewhere. */
	surface = point->surface;
	if (!surface || toplevel_from_wlr_surface(surface, &c, &l) < 0)
		return;

	sx = lx - (l ? l->scene->node.x : c->geometry.x);
	sy = ly - (l ? l->scene->node.y : c->geometry.y);

	wlr_seat_touch_notify_motion(seat, event->time_msec, event->touch_id, sx, sy);
}

static void
touchnotifyup(struct wl_listener *listener, void *data)
{
	struct wlr_touch_up_event *event = data;

	(void)listener;
	if (wlr_seat_touch_get_point(seat, event->touch_id))
		wlr_seat_touch_notify_up(seat, event->time_msec, event->touch_id);
}

static void
touchnotifycancel(struct wl_listener *listener, void *data)
{
	struct wlr_touch_cancel_event *event = data;
	struct wlr_touch_point *point;

	(void)listener;
	point = wlr_seat_touch_get_point(seat, event->touch_id);
	if (point)
		wlr_seat_touch_notify_cancel(seat, point->client);
}

static void
touchnotifyframe(struct wl_listener *listener, void *data)
{
	(void)listener;
	(void)data;
	wlr_seat_touch_notify_frame(seat);
}

static void
tablet_notify_proximity_in_for_cursor(struct wlr_tablet *tablet,
		struct wlr_tablet_tool *tool)
{
	TrackedTablet *tt;
	struct wlr_tablet_v2_tablet_tool *tool_v2;
	struct wlr_surface *surface = NULL;
	double sx = 0.0, sy = 0.0;

	if (!tablet_v2_mgr)
		return;

	tt = find_tracked_tablet(tablet);
	if (!tt || !tt->tablet_v2)
		return;

	tool_v2 = get_or_create_tablet_v2_tool(tablet, tool);
	if (!tool_v2)
		return;

	xytonode(cursor->x, cursor->y, &surface, NULL, NULL, NULL, NULL, &sx, &sy);
	if (!surface)
		return;

	if (!wlr_surface_accepts_tablet_v2(surface, tt->tablet_v2))
		return;

	wlr_tablet_v2_tablet_tool_notify_proximity_in(tool_v2, tt->tablet_v2, surface);
}

static void
tablet_apply_absolute_motion(struct wlr_tablet *tablet,
		struct wlr_tablet_tool *tool, uint32_t time_msec,
		double x, double y)
{
	struct InputSettings s;
	double lx, ly, dx, dy;

	resolve_tablet_settings(tablet, tool, &s);
	tablet_map_coords(&s, x, y, &lx, &ly);
	dx = lx - cursor->x;
	dy = ly - cursor->y;

	motionnotify(time_msec, &tablet->base, dx, dy, dx, dy);
}

static void
tablet_apply_relative_motion(struct wlr_tablet *tablet,
		struct wlr_tablet_tool *tool, uint32_t time_msec,
		double dx, double dy)
{
	motionnotify(time_msec, &tablet->base, dx, dy, dx, dy);
}

static void
tablet_apply_motion(struct wlr_tablet *tablet, struct wlr_tablet_tool *tool,
		uint32_t time_msec, double x, double y, double dx, double dy)
{
	struct InputSettings s;
	resolve_tablet_settings(tablet, tool, &s);
	const char *tool_mode = s.tool_mode ? s.tool_mode : "absolute";

	if (strcmp(tool_mode, "relative") == 0) {
		tablet_apply_relative_motion(tablet, tool, time_msec, dx, dy);
	} else {
		if (strcmp(tool_mode, "absolute") != 0) {
			wlr_log(WLR_INFO,
					"[tablet] unknown tool_mode '%s', falling back to absolute",
					tool_mode);
		}

		tablet_apply_absolute_motion(tablet, tool, time_msec, x, y);
	}
}

static void
tablet_apply_motion_absoluteonly(struct wlr_tablet *tablet,
		struct wlr_tablet_tool *tool, uint32_t time_msec, double x, double y)
{
	struct InputSettings s;
	resolve_tablet_settings(tablet, tool, &s);
	const char *tool_mode = s.tool_mode ? s.tool_mode : "absolute";

	if (strcmp(tool_mode, "relative") == 0) {
		/* Nothing to do. */
		return;
	}

	if (strcmp(tool_mode, "absolute") != 0) {
		wlr_log(WLR_INFO,
				"[tablet] unknown tool_mode '%s', falling back to absolute",
				tool_mode);
	}

	tablet_apply_absolute_motion(tablet, tool, time_msec, x, y);
}

static void
tabletnotifyaxis(struct wl_listener *listener, void *data)
{
	TrackedTablet *tt = wl_container_of(listener, tt, axis);
	struct wlr_tablet_tool_axis_event *event = data;
	struct wlr_tablet_v2_tablet_tool *tool_v2 = NULL;
	TrackedTabletTool *ttt;
	struct wlr_surface *surface = NULL;
	double sx = 0.0, sy = 0.0;
	double x, y, tilt_x, tilt_y;
	bool updated_x, updated_y, has_xy;
	bool updated_tilt_x, updated_tilt_y, has_tilt;

	updated_x = event->updated_axes & WLR_TABLET_TOOL_AXIS_X;
	updated_y = event->updated_axes & WLR_TABLET_TOOL_AXIS_Y;
	updated_tilt_x = event->updated_axes & WLR_TABLET_TOOL_AXIS_TILT_X;
	updated_tilt_y = event->updated_axes & WLR_TABLET_TOOL_AXIS_TILT_Y;

	/* wlroots backends (e.g. libinput) only fill in x/y for the axes that
	 * actually changed - a tool dragged along a single axis near the
	 * tablet's edge is a normal, frequent event, not a malformed one, and
	 * the other field is left at 0 rather than the tool's real position.
	 * Track each tool's last known position so a single-axis update still
	 * moves the cursor instead of being dropped, or worse, snapping to
	 * (0, y)/(x, 0) if we trusted the unset field. */
	ttt = find_or_create_tracked_tablet_tool(tt->tablet, event->tool);

	x = (updated_x || !ttt) ? event->x : ttt->last_x;
	y = (updated_y || !ttt) ? event->y : ttt->last_y;
	has_xy = (updated_x || (ttt && ttt->has_x)) && (updated_y || (ttt && ttt->has_y));

	/* Same reasoning applies to tilt: WLR_TABLET_TOOL_AXIS_TILT_X and
	 * _TILT_Y are independent bits, so a report that only changed one of
	 * them must not be treated as "no tilt update" nor have the other
	 * axis read back as 0. */
	tilt_x = (updated_tilt_x || !ttt) ? event->tilt_x : ttt->last_tilt_x;
	tilt_y = (updated_tilt_y || !ttt) ? event->tilt_y : ttt->last_tilt_y;
	has_tilt = (updated_tilt_x || (ttt && ttt->has_tilt_x))
		&& (updated_tilt_y || (ttt && ttt->has_tilt_y));

	if (ttt) {
		if (updated_x) {
			ttt->last_x = event->x;
			ttt->has_x = true;
		}
		if (updated_y) {
			ttt->last_y = event->y;
			ttt->has_y = true;
		}
		if (updated_tilt_x) {
			ttt->last_tilt_x = event->tilt_x;
			ttt->has_tilt_x = true;
		}
		if (updated_tilt_y) {
			ttt->last_tilt_y = event->tilt_y;
			ttt->has_tilt_y = true;
		}
	}

	if (has_xy) {
		tablet_apply_motion(tt->tablet, event->tool, event->time_msec, x, y, event->dx, event->dy);
	}

	tool_v2 = get_or_create_tablet_v2_tool(tt->tablet, event->tool);
	if (tool_v2) {
		if (has_xy) {
			tablet_notify_proximity_in_for_cursor(tt->tablet, event->tool);
			xytonode(cursor->x, cursor->y, &surface, NULL, NULL, NULL, NULL, &sx, &sy);
			if (surface && tt->tablet_v2
					&& wlr_surface_accepts_tablet_v2(surface, tt->tablet_v2))
				wlr_tablet_v2_tablet_tool_notify_motion(tool_v2, sx, sy);
		}

		if (event->updated_axes & WLR_TABLET_TOOL_AXIS_PRESSURE)
			wlr_tablet_v2_tablet_tool_notify_pressure(tool_v2, event->pressure);
		if (event->updated_axes & WLR_TABLET_TOOL_AXIS_DISTANCE)
			wlr_tablet_v2_tablet_tool_notify_distance(tool_v2, event->distance);
		if (has_tilt)
			wlr_tablet_v2_tablet_tool_notify_tilt(tool_v2, tilt_x, tilt_y);
		if (event->updated_axes & WLR_TABLET_TOOL_AXIS_ROTATION)
			wlr_tablet_v2_tablet_tool_notify_rotation(tool_v2, event->rotation);
		if (event->updated_axes & WLR_TABLET_TOOL_AXIS_SLIDER)
			wlr_tablet_v2_tablet_tool_notify_slider(tool_v2, event->slider);
		if (event->updated_axes & WLR_TABLET_TOOL_AXIS_WHEEL)
			wlr_tablet_v2_tablet_tool_notify_wheel(tool_v2, event->wheel_delta, 0);
	}
	wlr_seat_pointer_notify_frame(seat);
}

static void
tabletnotifyproximity(struct wl_listener *listener, void *data)
{
	TrackedTablet *tt = wl_container_of(listener, tt, proximity);
	struct wlr_tablet_tool_proximity_event *event = data;
	struct wlr_tablet_v2_tablet_tool *tool_v2;

	tool_v2 = get_or_create_tablet_v2_tool(tt->tablet, event->tool);
	if (!tool_v2)
		return;

	if (event->state == WLR_TABLET_TOOL_PROXIMITY_IN) {
		tablet_apply_motion_absoluteonly(tt->tablet, event->tool, event->time_msec, event->x, event->y);
		tablet_notify_proximity_in_for_cursor(tt->tablet, event->tool);
	} else {
		wlr_tablet_v2_tablet_tool_notify_proximity_out(tool_v2);
		/* Refresh wl_pointer focus/cursor immediately after stylus leave. */
		motionnotify(0, NULL, 0, 0, 0, 0);
	}
}

static void
tabletnotifytip(struct wl_listener *listener, void *data)
{
	TrackedTablet *tt = wl_container_of(listener, tt, tip);
	struct wlr_tablet_tool_tip_event *event = data;
	struct wlr_pointer_button_event button_event = {0};
	struct wlr_tablet_v2_tablet_tool *tool_v2;

	tablet_apply_motion_absoluteonly(tt->tablet, event->tool, event->time_msec, event->x, event->y);

	button_event.time_msec = event->time_msec;
	button_event.button = BTN_LEFT;
	button_event.state = event->state == WLR_TABLET_TOOL_TIP_DOWN
		? WL_POINTER_BUTTON_STATE_PRESSED
		: WL_POINTER_BUTTON_STATE_RELEASED;

	tool_v2 = get_or_create_tablet_v2_tool(tt->tablet, event->tool);
	if (tool_v2) {
		tablet_notify_proximity_in_for_cursor(tt->tablet, event->tool);
		if (button_event.state == WL_POINTER_BUTTON_STATE_PRESSED)
			wlr_tablet_v2_tablet_tool_notify_down(tool_v2);
		else
			wlr_tablet_v2_tablet_tool_notify_up(tool_v2);
	}

	/* Routed through buttonpress() rather than calling
	 * wlr_seat_pointer_notify_button() directly: buttonpress() is where
	 * Lua button-binding dispatch (click-to-focus/raise) happens. A tip
	 * on an unfocused window must focus/raise it the same way a mouse
	 * click would - a raw notify_button() call sends the client the click
	 * but skips that dispatch entirely. The tablet tool already drives a
	 * real, hovering cursor (tablet_apply_motion() always calls
	 * motionnotify()), so tip down/up map directly onto press/release. */
	buttonpress(NULL, &button_event);
	wlr_seat_pointer_notify_frame(seat);
	wlr_idle_notifier_v1_notify_activity(idle_notifier, seat);
	some_notify_activity();
}

static void
tabletnotifybutton(struct wl_listener *listener, void *data)
{
	TrackedTablet *tt = wl_container_of(listener, tt, button);
	struct wlr_tablet_tool_button_event *event = data;
	struct wlr_tablet_v2_tablet_tool *tool_v2;
	enum zwp_tablet_pad_v2_button_state state;

	tool_v2 = get_or_create_tablet_v2_tool(tt->tablet, event->tool);
	if (!tool_v2)
		return;

	tablet_notify_proximity_in_for_cursor(tt->tablet, event->tool);
	state = event->state == WLR_BUTTON_PRESSED
		? ZWP_TABLET_PAD_V2_BUTTON_STATE_PRESSED
		: ZWP_TABLET_PAD_V2_BUTTON_STATE_RELEASED;
	wlr_tablet_v2_tablet_tool_notify_button(tool_v2, event->button, state);
}

static void
tabletpadnotifybutton(struct wl_listener *listener, void *data)
{
	TrackedTabletPad *tp = wl_container_of(listener, tp, button);
	struct wlr_tablet_pad_button_event *event = data;
	enum zwp_tablet_pad_v2_button_state state;

	if (!tp->pad_v2)
		return;

	tabletpad_set_focus_for_cursor(tp);
	if (!tp->current_surface)
		return;

	state = event->state == WLR_BUTTON_PRESSED
		? ZWP_TABLET_PAD_V2_BUTTON_STATE_PRESSED
		: ZWP_TABLET_PAD_V2_BUTTON_STATE_RELEASED;
	wlr_tablet_v2_tablet_pad_notify_mode(tp->pad_v2, event->group,
		event->mode, event->time_msec);
	wlr_tablet_v2_tablet_pad_notify_button(tp->pad_v2, event->button,
		event->time_msec, state);
}

static void
tabletpadnotifyring(struct wl_listener *listener, void *data)
{
	TrackedTabletPad *tp = wl_container_of(listener, tp, ring);
	struct wlr_tablet_pad_ring_event *event = data;
	bool finger;

	if (!tp->pad_v2)
		return;

	tabletpad_set_focus_for_cursor(tp);
	if (!tp->current_surface)
		return;

	finger = event->source == WLR_TABLET_PAD_RING_SOURCE_FINGER;
	wlr_tablet_v2_tablet_pad_notify_ring(tp->pad_v2, event->ring,
		event->position, finger, event->time_msec);
}

static void
tabletpadnotifystrip(struct wl_listener *listener, void *data)
{
	TrackedTabletPad *tp = wl_container_of(listener, tp, strip);
	struct wlr_tablet_pad_strip_event *event = data;
	bool finger;

	if (!tp->pad_v2)
		return;

	tabletpad_set_focus_for_cursor(tp);
	if (!tp->current_surface)
		return;

	finger = event->source == WLR_TABLET_PAD_STRIP_SOURCE_FINGER;
	wlr_tablet_v2_tablet_pad_notify_strip(tp->pad_v2, event->strip,
		event->position, finger, event->time_msec);
}

static void
tabletpadnotifyattach(struct wl_listener *listener, void *data)
{
	TrackedTabletPad *tp = wl_container_of(listener, tp, attach_tablet);
	TrackedTablet *tt;

	tt = find_tracked_tablet_by_attach_payload(data);
	if (tt)
		tabletpad_attach_tablet(tp, tt->tablet);
	else
		tabletpad_attach_tablet(tp, NULL);
}

static void
createswitch(struct wlr_switch *sw)
{
	TrackedSwitch *ts = ecalloc(1, sizeof(*ts));

	ts->switch_dev = sw;
	LISTEN(&sw->events.toggle, &ts->toggle, switchevent);
	LISTEN(&sw->base.events.destroy, &ts->destroy, destroyswitchtracker);
}

static void
createtablet(struct wlr_tablet *tablet)
{
	TrackedTablet *tt = ecalloc(1, sizeof(*tt));

	tt->tablet = tablet;
	tt->tablet_v2 = tablet_v2_mgr
		? wlr_tablet_create(tablet_v2_mgr, seat, &tablet->base)
		: NULL;
	wl_list_insert(&tracked_tablets, &tt->link);

	LISTEN(&tablet->events.axis, &tt->axis, tabletnotifyaxis);
	LISTEN(&tablet->events.proximity, &tt->proximity, tabletnotifyproximity);
	LISTEN(&tablet->events.tip, &tt->tip, tabletnotifytip);
	LISTEN(&tablet->events.button, &tt->button, tabletnotifybutton);
	LISTEN(&tablet->base.events.destroy, &tt->destroy, destroytrackedtablet);

	/* Apply settings from globalconf to actual wlr_input_device(s), thus tablet tools,
	 * such as pens and pencils are excluded */
	apply_input_settings_to_device(&tablet->base);

	wlr_cursor_attach_input_device(cursor, &tablet->base);

	wlr_log(WLR_INFO,
		"[tablet] new device name=%s size_mm=%.1fx%.1f vid=0x%04x pid=0x%04x",
		tablet->base.name ? tablet->base.name : "(unknown)",
		tablet->width_mm,
		tablet->height_mm,
		tablet->usb_vendor_id,
		tablet->usb_product_id);

	if (!tt->tablet_v2)
		wlr_log(WLR_INFO, "[tablet] tablet-v2 registration unavailable for device=%s",
			tablet->base.name ? tablet->base.name : "(unknown)");

	/* Pair with any already-known pad from the same physical hardware. */
	{
		TrackedTabletPad *tp;
		wl_list_for_each(tp, &tracked_tablet_pads, link) {
			if (tablet_pad_shares_libinput_group(tp->pad, tablet))
				tabletpad_attach_tablet(tp, tablet);
		}
	}
}

static void
createtabletpad(struct wlr_tablet_pad *pad)
{
	TrackedTabletPad *tp = ecalloc(1, sizeof(*tp));

	tp->pad = pad;
	tp->pad_v2 = tablet_v2_mgr
		? wlr_tablet_pad_create(tablet_v2_mgr, seat, &pad->base)
		: NULL;
	wl_list_insert(&tracked_tablet_pads, &tp->link);
	wl_list_init(&tp->surface_destroy.link);

	LISTEN(&pad->events.button, &tp->button, tabletpadnotifybutton);
	LISTEN(&pad->events.ring, &tp->ring, tabletpadnotifyring);
	LISTEN(&pad->events.strip, &tp->strip, tabletpadnotifystrip);
	LISTEN(&pad->events.attach_tablet, &tp->attach_tablet, tabletpadnotifyattach);
	LISTEN(&pad->base.events.destroy, &tp->destroy, destroytrackedtabletpad);

	/* Apply settings from globalconf to libinput device */
	apply_input_settings_to_device(&pad->base);

	wlr_log(WLR_INFO,
		"[tablet-pad] new device name=%s buttons=%zu rings=%zu strips=%zu",
		pad->base.name ? pad->base.name : "(unknown)",
		pad->button_count,
		pad->ring_count,
		pad->strip_count);

	if (!tp->pad_v2)
		wlr_log(WLR_INFO, "[tablet-pad] tablet-v2 registration unavailable for device=%s",
			pad->base.name ? pad->base.name : "(unknown)");

	/* Pair with any already-known tablet from the same physical hardware. */
	{
		TrackedTablet *tt;
		wl_list_for_each(tt, &tracked_tablets, link) {
			if (tablet_pad_shares_libinput_group(pad, tt->tablet)) {
				tabletpad_attach_tablet(tp, tt->tablet);
				break;
			}
		}
	}
}

static void
createtouch(struct wlr_touch *touch)
{
	TrackedTouch *tc = ecalloc(1, sizeof(*tc));

	tc->touch = touch;
	wl_list_insert(&tracked_touches, &tc->link);

	LISTEN(&touch->events.down, &tc->down, touchnotifydown);
	LISTEN(&touch->events.up, &tc->up, touchnotifyup);
	LISTEN(&touch->events.motion, &tc->motion, touchnotifymotion);
	LISTEN(&touch->events.cancel, &tc->cancel, touchnotifycancel);
	LISTEN(&touch->events.frame, &tc->frame, touchnotifyframe);
	LISTEN(&touch->base.events.destroy, &tc->destroy, destroytrackedtouch);

	/* Apply settings from globalconf to libinput device */
	apply_input_settings_to_device(&touch->base);

	wlr_cursor_attach_input_device(cursor, &touch->base);

	wlr_log(WLR_INFO, "[touch] new device name=%s",
		touch->base.name ? touch->base.name : "(unknown)");
}

void
createpointer(struct wlr_pointer *pointer)
{
	TrackedPointer *tp;

	/* Apply settings from globalconf */
	apply_input_settings_to_device(&pointer->base);

	/* Track this device for runtime reconfiguration */
	tp = ecalloc(1, sizeof(*tp));
	tp->pointer = pointer;
	wl_list_insert(&tracked_pointers, &tp->link);
	LISTEN(&pointer->base.events.destroy, &tp->destroy, destroytrackedpointer);

	wlr_cursor_attach_input_device(cursor, &pointer->base);
}

/* keyboard-shortcuts-inhibit-v1: lets a client (lan-mouse capture surface,
 * VM viewer, remote desktop, nested compositor) receive key combos that
 * would otherwise trigger compositor keybindings. Like sway, every inhibitor
 * is activated right away; whether it applies is decided per key event by
 * checking it against the surface that currently has keyboard focus. */
static void
createshortcutsinhibitor(struct wl_listener *listener, void *data)
{
	struct wlr_keyboard_shortcuts_inhibitor_v1 *inhibitor = data;
	wlr_keyboard_shortcuts_inhibitor_v1_activate(inhibitor);
}

/* True if the surface with keyboard focus has an active shortcuts inhibitor. */
static bool
shortcuts_inhibited(void)
{
	struct wlr_surface *focused = seat->keyboard_state.focused_surface;
	struct wlr_keyboard_shortcuts_inhibitor_v1 *inhibitor;

	if (!focused || !shortcuts_inhibit_mgr)
		return false;
	wl_list_for_each(inhibitor, &shortcuts_inhibit_mgr->inhibitors, link) {
		if (inhibitor->surface == focused && inhibitor->seat == seat
				&& inhibitor->active)
			return true;
	}
	return false;
}

void
createpointerconstraint(struct wl_listener *listener, void *data)
{
	struct wlr_pointer_constraint_v1 *constraint = data;
	PointerConstraint *pointer_constraint = ecalloc(1, sizeof(*pointer_constraint));
	pointer_constraint->constraint = constraint;
	LISTEN(&pointer_constraint->constraint->events.destroy,
			&pointer_constraint->destroy, destroypointerconstraint);

	/* If this constraint's surface already has keyboard focus, activate it */
	if (constraint->surface == seat->keyboard_state.focused_surface)
		cursorconstrain(constraint);
}

void
createpopup(struct wl_listener *listener, void *data)
{
	/* This event is raised when a client (either xdg-shell or layer-shell)
	 * creates a new popup. */
	struct wlr_xdg_popup *popup = data;
	Popup *p = ecalloc(1, sizeof(*p));

	p->popup = popup;
	p->root = NULL;  /* Set in commitpopup after finding toplevel */

	LISTEN(&popup->base->surface->events.commit, &p->commit, commitpopup);
	LISTEN(&popup->events.reposition, &p->reposition, repositionpopup);
	LISTEN(&popup->events.destroy, &p->destroy, destroypopup);
}

void
cursorconstrain(struct wlr_pointer_constraint_v1 *constraint)
{
	if (active_constraint == constraint)
		return;

	if (active_constraint)
		wlr_pointer_constraint_v1_send_deactivated(active_constraint);

	active_constraint = constraint;

	if (active_constraint)
		wlr_pointer_constraint_v1_send_activated(active_constraint);
}

void
cursorframe(struct wl_listener *listener, void *data)
{
	/* This event is forwarded by the cursor when a pointer emits a frame
	 * event. Frame events are sent after regular pointer events to group
	 * multiple events together. For instance, two axis events may happen at the
	 * same time, in which case a frame event won't be sent in between. */
	/* Notify the client with pointer focus of the frame event. */
	wlr_seat_pointer_notify_frame(seat);
}

void
cursorwarptohint(void)
{
	Client *c = NULL;
	double sx = active_constraint->current.cursor_hint.x;
	double sy = active_constraint->current.cursor_hint.y;

	toplevel_from_wlr_surface(active_constraint->surface, &c, NULL);
	if (c && active_constraint->current.cursor_hint.enabled) {
		wlr_cursor_warp(cursor, NULL, sx + c->geometry.x + c->bw, sy + c->geometry.y + c->bw);
		wlr_seat_pointer_warp(active_constraint->seat, sx, sy);
	}
}

void
destroydecoration(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, destroy_decoration);

	wl_list_remove(&c->destroy_decoration.link);
	wl_list_remove(&c->set_decoration_mode.link);
	c->decoration = NULL;
}

void
destroydrag(struct wl_listener *listener, void *data)
{
	Client *c = focustop(selmon);

	/* seat->drag is already NULL at this point (wlroots clears it before
	 * emitting destroy). Re-focus so border colors are properly updated.
	 *
	 * focusclient() skips border color updates when the same client is
	 * already focused (early return at surface == old check), so explicitly
	 * apply the focus color here for the common case where the focused
	 * client didn't change during the drag. */
	if (c && !client_is_unmanaged(c))
		client_set_border_color(c, get_focuscolor());
	focusclient(c, 0);
	motionnotify(0, NULL, 0, 0, 0, 0);
	wl_list_remove(&listener->link);
	free(listener);

	drag_source_client = NULL;
}

void
destroydragicon(struct wl_listener *listener, void *data)
{
	wl_list_remove(&listener->link);
	free(listener);
}

/* wlroots emits the inhibitor destroy signal before unlinking it from
 * idle_inhibit_mgr->inhibitors, so a recompute here would still count the
 * dying inhibitor and, if its surface is still mapped, latch idle timers
 * off with nothing left to ever recompute. Defer to the end of the current
 * dispatch (same pattern as pending_flush_source, see #530). */
static struct wl_event_source *pending_idle_recompute;

static void
recompute_idle_inhibit_idle(void *data)
{
	pending_idle_recompute = NULL;
	some_recompute_idle_inhibit();
}

void
destroyidleinhibitor(struct wl_listener *listener, void *data)
{
	if (!pending_idle_recompute)
		pending_idle_recompute = wl_event_loop_add_idle(event_loop,
			recompute_idle_inhibit_idle, NULL);

	wl_list_remove(&listener->link);
	free(listener);
}

void
destroylayersurfacenotify(struct wl_listener *listener, void *data)
{
	LayerSurface *l = wl_container_of(listener, l, destroy);

	/* Defensive: clear exclusive_focus if the destroyed surface held it
	 * (shouldn't happen per Wayland spec - unmap fires before destroy) */
	if (l == exclusive_focus)
		exclusive_focus = NULL;

	wl_list_remove(&l->link);
	wl_list_remove(&l->destroy.link);
	wl_list_remove(&l->unmap.link);
	wl_list_remove(&l->surface_commit.link);
	wlr_scene_node_destroy(&l->scene->node);
	wlr_scene_node_destroy(&l->popups->node);
	free(l);
}

void
destroylock(SessionLock *lock, int unlock)
{
	wlr_seat_keyboard_notify_clear_focus(seat);
	if ((locked = !unlock))
		goto destroy;

	wlr_scene_node_set_enabled(&locked_bg->node, 0);

	focus_restore(selmon);
	motionnotify(0, NULL, 0, 0, 0, 0);

destroy:
	wl_list_remove(&lock->new_surface.link);
	wl_list_remove(&lock->unlock.link);
	wl_list_remove(&lock->destroy.link);

	wlr_scene_node_destroy(&lock->scene->node);
	cur_lock = NULL;
	free(lock);
}

void
destroylocksurface(struct wl_listener *listener, void *data)
{
	Monitor *m = wl_container_of(listener, m, destroy_lock_surface);
	struct wlr_session_lock_surface_v1 *surface, *lock_surface = m->lock_surface;

	m->lock_surface = NULL;
	wl_list_remove(&m->destroy_lock_surface.link);

	if (lock_surface->surface != seat->keyboard_state.focused_surface)
		return;

	if (locked && cur_lock && !wl_list_empty(&cur_lock->surfaces)) {
		surface = wl_container_of(cur_lock->surfaces.next, surface, link);
		client_notify_enter(surface->surface, wlr_seat_get_keyboard(seat));
	} else if (!locked) {
		focus_restore(selmon);
	} else {
		wlr_seat_keyboard_clear_focus(seat);
	}
}

/* ==========================================================================
 * Lua Lock API Implementation
 * ========================================================================== */

/* Stores the focused client before locking, for restoration on unlock */
static Client *pre_lock_focused_client = NULL;

/** Activate Lua-controlled lock mode
 * - Promotes lock surface and cover surfaces to LyrBlock
 * - Gives keyboard focus to lock surface
 */
void
some_activate_lua_lock(void)
{
	drawin_t *lock_surface = some_get_lua_lock_surface();
	int cover_count;
	drawin_t **covers = some_get_lua_lock_covers(&cover_count);

	/* Save currently focused client for restoration on unlock. */
	pre_lock_focused_client = globalconf.focus.client;

	/* Clear current keyboard focus */
	wlr_seat_keyboard_notify_clear_focus(seat);

	/* Stop any active mousegrabber to prevent Lua callbacks executing
	 * during lock (e.g., client resize/move operations) */
	if (mousegrabber_isrunning()) {
		lua_State *L = globalconf_get_lua_State();
		luaA_mousegrabber_stop(L);
	}

	/* Enable the compositor-level background rect in LyrBlock.
	 * This provides an opaque safety net behind all lock surfaces so that
	 * desktop content is never visible, even on screens that have no
	 * Lua-created cover wibox (e.g. hotplugged monitors). */
	wlr_scene_node_set_enabled(&locked_bg->node, 1);

	/* Promote all cover surfaces to LyrBlock so they hide desktop content
	 * on secondary monitors */
	for (int i = 0; i < cover_count; i++)
		some_promote_lock_cover(covers[i]);

	/* Promote lock surface to LyrBlock and raise above covers */
	if (lock_surface && lock_surface->scene_tree) {
		wlr_scene_node_reparent(&lock_surface->scene_tree->node, layers[LyrBlock]);
		wlr_scene_node_raise_to_top(&lock_surface->scene_tree->node);
	}
}

/** The scene half of deactivating the lock: layers only, no Lua. */
static void
lua_lock_scene_restore(void)
{
	drawin_t *lock_surface = some_get_lua_lock_surface();
	int cover_count;
	drawin_t **covers = some_get_lua_lock_covers(&cover_count);

	/* Disable compositor-level lock background */
	wlr_scene_node_set_enabled(&locked_bg->node, 0);

	/* Move lock surface back to normal layer (LyrWibox) */
	if (lock_surface && lock_surface->scene_tree) {
		wlr_scene_node_reparent(&lock_surface->scene_tree->node, layers[LyrWibox]);
	}

	/* Move cover surfaces back to normal layers via stack_refresh() */
	for (int i = 0; i < cover_count; i++) {
		if (covers[i] && covers[i]->scene_tree) {
			wlr_scene_node_reparent(&covers[i]->scene_tree->node, layers[LyrWibox]);
		}
	}

	/* Let stack_refresh() sort everything back to proper layers */
	stack_refresh();
}

/** Deactivate Lua-controlled lock mode
 * - Restores lock surface and covers to normal layers
 * - Restores normal focus
 */
void
some_deactivate_lua_lock(void)
{
	lua_lock_scene_restore();

	/* Restore focus to pre-lock client if still valid, otherwise top client */
	if (pre_lock_focused_client && pre_lock_focused_client->scene) {
		focusclient(pre_lock_focused_client, 1);
	} else {
		focus_restore(selmon);
	}
	pre_lock_focused_client = NULL;
	motionnotify(0, NULL, 0, 0, 0, 0);
}

/** Deactivate Lua-controlled lock mode without touching Lua.
 *
 * For the config-timeout abort, which unlocks on a state siglongjmp left
 * mid-execution. The focus tail of some_deactivate_lua_lock() reaches
 * request::focus_restore, property::urgent and the unfocus signals, none of
 * which may run on that state. The scene is restored either way, since the
 * lock UI is destroyed by the rebuild that follows.
 */
void
some_deactivate_lua_lock_no_focus(void)
{
	lua_lock_scene_restore();
	pre_lock_focused_client = NULL;
}

/** Promote a single cover to LyrBlock during an active lock.
 * Re-raises the interactive lock surface above the new cover so it
 * stays on top of all covers. */
void
some_promote_lock_cover(drawin_t *d)
{
	if (d && d->scene_tree) {
		wlr_scene_node_reparent(&d->scene_tree->node, layers[LyrBlock]);
		wlr_scene_node_raise_to_top(&d->scene_tree->node);
		drawin_t *lock_surface = some_get_lua_lock_surface();
		if (lock_surface && lock_surface->scene_tree)
			wlr_scene_node_raise_to_top(&lock_surface->scene_tree->node);
	}
}

/** Clear pre_lock_focused_client if it matches the given client.
 * Called from client_unmanage() to prevent use-after-free on unlock. */
void
some_clear_pre_lock_client(Client *c)
{
	if (c == pre_lock_focused_client)
		pre_lock_focused_client = NULL;
}

/** Check if ext-session-lock-v1 is currently active */
int
some_is_ext_session_locked(void)
{
	return locked;
}

static struct wlr_scene_tree *
surface_scene_tree_from_data(struct wlr_surface *surface)
{
	return surface ? surface->data : NULL;
}

static void
surface_clear_scene_data(struct wlr_surface *surface, struct wlr_scene_tree *st)
{
	if (!surface || surface->data != st)
		return;

	surface->data = NULL;
}

static void
client_scene_node_destroy(Client* c) {
	if (client_has_surface(c)) {
		struct wlr_surface *surface = client_surface(c);
		surface_clear_scene_data(surface, c->popups);
	}
	/* c->popups and c->scene_surface are both descendants of c->scene,
	 * destroyed recursively along with it. */
	wlr_scene_node_destroy(&c->scene->node);
	c->scene = NULL;
	c->scene_surface = NULL;
	c->popups = NULL;
	memset(c->border, 0, sizeof(c->border));
}

/** Check if idle is effectively inhibited (for Lua API and idle timers). */
bool
some_is_idle_inhibited()
{
	int unused_lx, unused_ly;
	struct wlr_idle_inhibitor_v1 *inhibitor;

	if (!idle_inhibit_mgr)
		return false;

	wl_list_for_each(inhibitor, &idle_inhibit_mgr->inhibitors, link) {
		/* An unmapped surface must not inhibit, and its scene tree may
		 * already be gone (the !tree case below counts as inhibited). */
		if (!inhibitor->surface->mapped)
			continue;

		struct wlr_surface *surface = wlr_surface_get_root_surface(inhibitor->surface);
		struct wlr_scene_tree *tree = surface_scene_tree_from_data(surface);

		if (globalconf.appearance.bypass_surface_visibility || !tree ||
				wlr_scene_node_coords(&tree->node, &unused_lx, &unused_ly))
			return true;
	}

	return false;
}

int
some_idle_inhibitor_count(void)
{
	int count = 0;
	struct wlr_idle_inhibitor_v1 *inhibitor;

	if (!idle_inhibit_mgr)
		return 0;

	wl_list_for_each(inhibitor, &idle_inhibit_mgr->inhibitors, link) {
		count++;
	}
	return count;
}

int
some_push_idle_inhibitors(lua_State *L)
{
	int idx = 1;
	int lx, ly;
	struct wlr_idle_inhibitor_v1 *inhibitor;

	if (!idle_inhibit_mgr) {
		lua_newtable(L);
		return 1;
	}

	lua_newtable(L);
	wl_list_for_each(inhibitor, &idle_inhibit_mgr->inhibitors, link) {
		struct wlr_surface *surface = wlr_surface_get_root_surface(inhibitor->surface);
		struct wlr_scene_tree *tree = surface_scene_tree_from_data(surface);

		bool visible = globalconf.appearance.bypass_surface_visibility
			|| (!tree || wlr_scene_node_coords(&tree->node, &lx, &ly));

		Client *c = some_client_from_surface(surface);

		lua_createtable(L, 0, 2);

		if (c)
			luaA_object_push(L, c);
		else
			lua_pushnil(L);
		lua_setfield(L, -2, "client");

		lua_pushboolean(L, visible);
		lua_setfield(L, -2, "visible");

		lua_rawseti(L, -2, idx++);
	}
	return 1;
}

struct wl_list unmapped_clients = { &unmapped_clients, &unmapped_clients };

/** Remove all wl_listeners from a client.
 * Extracted from destroynotify's cleanup path. Handles XDG vs XWayland,
 * mapped vs unmapped states, decoration, and foreign_toplevel listeners.
 * Used by hot-reload to detach clients from wlroots signals before Lua GC.
 */
void
client_remove_all_listeners(client_t *c)
{
	wl_list_remove(&c->destroy.link);
	wl_list_remove(&c->set_title.link);
	wl_list_remove(&c->request_fullscreen.link);
#ifdef XWAYLAND
	if (c->client_type != XDGShell) {
		if (c->unmapped_link.next) {
			wl_list_remove(&c->unmapped_link);
			c->unmapped_link.next = c->unmapped_link.prev = NULL;
		}
		wl_list_remove(&c->activate.link);
		wl_list_remove(&c->associate.link);
		wl_list_remove(&c->configure.link);
		wl_list_remove(&c->dissociate.link);
		wl_list_remove(&c->set_hints.link);
		/* If associate was called, map/unmap listeners need cleanup */
		if (c->map.link.prev && c->map.link.next) {
			wl_list_remove(&c->map.link);
			wl_list_remove(&c->unmap.link);
		}
	} else
#endif
	{
		wl_list_remove(&c->initial_commit.link);
		/* commit.link is removed in unmapnotify for XDG clients.
		 * Only remove here if unmapnotify didn't run (c->scene still set). */
		if (c->scene) {
			wl_list_remove(&c->commit.link);
		}
		wl_list_remove(&c->map.link);
		wl_list_remove(&c->unmap.link);
		wl_list_remove(&c->maximize.link);
	}
	/* Clean up foreign toplevel handle if not already done by unmapnotify */
	if (c->toplevel_handle) {
		wl_list_remove(&c->foreign_request_activate.link);
		wl_list_remove(&c->foreign_request_close.link);
		wl_list_remove(&c->foreign_request_fullscreen.link);
		wl_list_remove(&c->foreign_request_maximize.link);
		wl_list_remove(&c->foreign_request_minimize.link);
		wlr_foreign_toplevel_handle_v1_destroy(c->toplevel_handle);
		c->toplevel_handle = NULL;
	}
	/* Clean up decoration listeners if decoration exists */
	if (c->decoration) {
		wl_list_remove(&c->set_decoration_mode.link);
		wl_list_remove(&c->destroy_decoration.link);
		c->decoration = NULL;
	}
}

/** Re-register all wl_listeners for a client after hot-reload.
 * Called after Lua state is rebuilt. Registers the appropriate set of listeners
 * based on client type (XDG vs XWayland) and mapped state (scene != NULL).
 *
 * For mapped clients: registers the "already mapped" listener set (commit, not
 * initial_commit; plus foreign_toplevel and decoration listeners).
 * For unmapped clients: registers the "pre-map" listener set matching
 * createnotify/createnotifyx11.
 */
void
client_reregister_listeners(client_t *c)
{
#ifdef XWAYLAND
	if (c->client_type != XDGShell) {
		struct wlr_xwayland_surface *xsurface = c->surface.xwayland;

		/* Core X11 listeners (from createnotifyx11) */
		LISTEN(&xsurface->events.associate, &c->associate, associatex11);
		LISTEN(&xsurface->events.destroy, &c->destroy, destroynotify);
		LISTEN(&xsurface->events.dissociate, &c->dissociate, dissociatex11);
		LISTEN(&xsurface->events.request_activate, &c->activate, activatex11);
		LISTEN(&xsurface->events.request_configure, &c->configure, configurex11);
		LISTEN(&xsurface->events.request_fullscreen, &c->request_fullscreen, fullscreennotify);
		LISTEN(&xsurface->events.set_hints, &c->set_hints, sethints);
		LISTEN(&xsurface->events.set_title, &c->set_title, updatetitle);

		/* An associated surface may exist before it maps. */
		if (xsurface->surface) {
			LISTEN(&xsurface->surface->events.map, &c->map, mapnotify);
			LISTEN(&xsurface->surface->events.unmap, &c->unmap, unmapnotify);
		} else {
			c->map.link.next = c->map.link.prev = NULL;
			c->unmap.link.next = c->unmap.link.prev = NULL;
		}
	} else
#endif
	{
		struct wlr_xdg_toplevel *toplevel = c->surface.xdg->toplevel;

		/* Core XDG listeners (from createnotify) */
		LISTEN(&toplevel->events.destroy, &c->destroy, destroynotify);
		LISTEN(&toplevel->events.request_fullscreen, &c->request_fullscreen, fullscreennotify);
		LISTEN(&toplevel->events.request_maximize, &c->maximize, maximizenotify);
		LISTEN(&toplevel->events.set_title, &c->set_title, updatetitle);

		if (c->scene) {
			/* Mapped: register commit (not initial_commit, since already mapped).
			 * Initialize initial_commit.link so client_remove_all_listeners
			 * can safely call wl_list_remove on it during consecutive reloads. */
			LISTEN(&c->surface.xdg->surface->events.commit, &c->commit, commitnotify);
			LISTEN(&c->surface.xdg->surface->events.map, &c->map, mapnotify);
			LISTEN(&c->surface.xdg->surface->events.unmap, &c->unmap, unmapnotify);
			wl_list_init(&c->initial_commit.link);
		} else {
			/* Unmapped: register initial_commit + map/unmap (from createnotify) */
			LISTEN(&c->surface.xdg->surface->events.commit, &c->initial_commit, initialcommitnotify);
			LISTEN(&c->surface.xdg->surface->events.map, &c->map, mapnotify);
			LISTEN(&c->surface.xdg->surface->events.unmap, &c->unmap, unmapnotify);
			wl_list_init(&c->commit.link);
		}
	}

	/* Note: foreign_toplevel_handle was destroyed by client_remove_all_listeners().
	 * A new handle is created during mapnotify's manage sequence in hot-reload
	 * phase F, so we do NOT recreate it here. c->toplevel_handle is NULL. */

	/* Re-register decoration listeners if decoration still exists */
	if (c->decoration) {
		LISTEN(&c->decoration->events.request_mode, &c->set_decoration_mode, requestdecorationmode);
		LISTEN(&c->decoration->events.destroy, &c->destroy_decoration, destroydecoration);
	}
}

/** Point every scene node that carries a back-pointer to this client at \a ptr.
 *
 * xytonode() reads these to answer "what is under the cursor", so each one
 * must name a live client_t. A hot-reload frees the old userdata and builds
 * new objects, so every node here has to be re-pointed: miss one and the
 * next motion event reads through freed memory.
 *
 * Keep this the only place that list lives.
 */
void
client_set_node_data(client_t *c, void *ptr)
{
	int i;

	if (c->scene)
		c->scene->node.data = ptr;
	if (c->scene_surface)
		c->scene_surface->node.data = ptr;
	if (c->popups)
		c->popups->node.data = ptr;
	for (i = 0; i < 4; i++)
		if (c->border[i])
			c->border[i]->node.data = ptr;
}

void
destroynotify(struct wl_listener *listener, void *data)
{
	/* Called when the xdg_toplevel is destroyed. */
	Client *c = wl_container_of(listener, c, destroy);
	bool already_unmanaged;
	int i;


	/* Safety: If Lua state destroyed during cleanup, skip client_unmanage()
	 * which emits signals. This should never happen with correct cleanup
	 * order, but guards against race conditions. */
	if (!globalconf_L) {
		/* Minimal cleanup: remove listeners only */
		client_remove_all_listeners(c);
		return;  /* Skip client_unmanage() */
	}

	/* client_unmanage() will handle invalidation at the proper time (AFTER signals are emitted).
	 * This matches AwesomeWM's pattern where c->window = XCB_NONE happens at the END of client_unmanage(). */

	/* Check if client is still in the clients array.
	 * For normal lifecycle: unmap → unmapnotify calls client_unmanage → destroy → destroynotify (skip unmanage).
	 * For edge case: destroy without unmap → client still in array, destroynotify must call client_unmanage. */
	already_unmanaged = true;
	for (i = 0; i < globalconf.clients.len; i++) {
		if (globalconf.clients.tab[i] == c) {
			already_unmanaged = false;  /* Found in array = NOT yet unmanaged */
			break;
		}
	}

	if (already_unmanaged) {
		/* Client already removed from array by unmapnotify, skip client_unmanage.
		 * client_unmanage(UNMAP) kept the Lua reference alive to allow
		 * re-mapping.  Release it now. */
		lua_State *L = globalconf_get_lua_State();
		luaA_object_unref(L, c);
	} else {
		/* Edge case: client still in array (destroyed without unmap), need to unmanage */
		client_unmanage(c, CLIENT_UNMANAGE_DESTROYED);
	}

	/* Clean up Wayland-specific listeners (not handled by client_unmanage) */
	client_remove_all_listeners(c);

	/* Note: Do NOT free(c) or metadata here - client_unmanage() called luaA_object_unref(),
	 * Lua GC will call client_wipe() to free metadata and eventually free(c).
	 * Manual free() bypasses Lua ref counting and causes use-after-free bugs. */
}

void
destroypointerconstraint(struct wl_listener *listener, void *data)
{
	PointerConstraint *pointer_constraint = wl_container_of(listener, pointer_constraint, destroy);

	if (active_constraint == pointer_constraint->constraint) {
		cursorwarptohint();
		active_constraint = NULL;
	}

	wl_list_remove(&pointer_constraint->destroy.link);
	free(pointer_constraint);
}

static void
destroyswitchtracker(struct wl_listener *listener, void *data)
{
	TrackedSwitch *ts = wl_container_of(listener, ts, destroy);
	wl_list_remove(&ts->toggle.link);
	wl_list_remove(&ts->destroy.link);
	free(ts);
}

static void
switchevent(struct wl_listener *listener, void *data)
{
	TrackedSwitch *ts = wl_container_of(listener, ts, toggle);
	struct wlr_switch_toggle_event *event = data;

	char* type;
	switch (event->switch_type) {
	case WLR_SWITCH_TYPE_LID:
		type = "lid";
		break;
	case WLR_SWITCH_TYPE_TABLET_MODE:
		type = "tablet_mode";
		break;
	case WLR_SWITCH_TYPE_KEYPAD_SLIDE:
		type = "keypad_slide";
		break;
	default:
		type = "unknown";
		break;
	}

	luaA_emit_signal_global_with_table("switch::toggle", 6,
		"device_name", ts->switch_dev && ts->switch_dev->base.name
			? ts->switch_dev->base.name : "",
		"type", type,
		"state", event->switch_state == WLR_SWITCH_STATE_ON ? "on" : "off");
}

static void
destroytrackedpointer(struct wl_listener *listener, void *data)
{
	TrackedPointer *tp = wl_container_of(listener, tp, destroy);
	wl_list_remove(&tp->destroy.link);
	wl_list_remove(&tp->link);
	free(tp);
}

static void
destroytrackedtablet(struct wl_listener *listener, void *data)
{
	TrackedTablet *tt = wl_container_of(listener, tt, destroy);
	TrackedTabletPad *tp;
	TrackedTabletTool *ttt;

	/* Other trackers keep raw struct wlr_tablet* back-references
	 * (attached_tablet / tool->tablet) that wlroots has no signal for;
	 * clear them here so they don't dangle once tt->tablet is freed. */
	wl_list_for_each(tp, &tracked_tablet_pads, link) {
		if (tp->attached_tablet == tt->tablet) {
			tabletpad_clear_focus(tp);
			tp->attached_tablet = NULL;
		}
	}

	wl_list_for_each(ttt, &tracked_tablet_tools, link) {
		if (ttt->tablet == tt->tablet)
			ttt->tablet = NULL;
	}

	wl_list_remove(&tt->axis.link);
	wl_list_remove(&tt->proximity.link);
	wl_list_remove(&tt->tip.link);
	wl_list_remove(&tt->button.link);
	wl_list_remove(&tt->destroy.link);
	wl_list_remove(&tt->link);
	free(tt);
}

static void
destroytrackedtabletpad(struct wl_listener *listener, void *data)
{
	TrackedTabletPad *tp = wl_container_of(listener, tp, destroy);

	wl_list_remove(&tp->button.link);
	wl_list_remove(&tp->ring.link);
	wl_list_remove(&tp->strip.link);
	wl_list_remove(&tp->attach_tablet.link);
	wl_list_remove(&tp->surface_destroy.link);
	wl_list_remove(&tp->destroy.link);
	wl_list_remove(&tp->link);
	free(tp);
}

static void
destroytrackedtablettool(struct wl_listener *listener, void *data)
{
	TrackedTabletTool *ttt = wl_container_of(listener, ttt, destroy);

	(void)data;
	wl_list_remove(&ttt->destroy.link);
	wl_list_remove(&ttt->link);
	free(ttt);
}

static void
destroytrackedtouch(struct wl_listener *listener, void *data)
{
	TrackedTouch *tc = wl_container_of(listener, tc, destroy);

	(void)data;
	wl_list_remove(&tc->down.link);
	wl_list_remove(&tc->up.link);
	wl_list_remove(&tc->motion.link);
	wl_list_remove(&tc->cancel.link);
	wl_list_remove(&tc->frame.link);
	wl_list_remove(&tc->destroy.link);
	wl_list_remove(&tc->link);
	free(tc);
}

void
destroysessionlock(struct wl_listener *listener, void *data)
{
	SessionLock *lock = wl_container_of(listener, lock, destroy);
	destroylock(lock, 0);
}

void
destroykeyboardgroup(struct wl_listener *listener, void *data)
{
	KeyboardGroup *group = wl_container_of(listener, group, destroy);
	wl_list_remove(&group->link);
	wl_event_source_remove(group->key_repeat_source);
	wl_list_remove(&group->key.link);
	wl_list_remove(&group->modifiers.link);
	wl_list_remove(&group->destroy.link);
	wlr_keyboard_group_destroy(group->wlr_group);
	free(group);
}

Monitor *
dirtomon(enum wlr_direction dir)
{
	struct wlr_output *next;
	if (!wlr_output_layout_get(output_layout, selmon->wlr_output))
		return selmon;
	if ((next = wlr_output_layout_adjacent_output(output_layout,
			dir, selmon->wlr_output, selmon->m.x, selmon->m.y)))
		return next->data;
	if ((next = wlr_output_layout_farthest_output(output_layout,
			dir ^ (WLR_DIRECTION_LEFT|WLR_DIRECTION_RIGHT),
			selmon->wlr_output, selmon->m.x, selmon->m.y)))
		return next->data;
	return selmon;
}

/** Update pointer constraint for a surface.
 * Called from somewm_api.c when Lua changes focus - games need pointer
 * constraints to follow keyboard focus for mouse lock to work. */
void
some_update_pointer_constraint(struct wlr_surface *surface)
{
	if (!surface)
		return;
	cursorconstrain(wlr_pointer_constraints_v1_constraint_for_surface(
		pointer_constraints, surface, seat));
}

void
focusclient(Client *c, int lift)
{
	struct wlr_surface *old = seat->keyboard_state.focused_surface;
	int unused_lx, unused_ly, old_client_type;
	Client *old_c = NULL;
	LayerSurface *old_l = NULL;
	struct wlr_surface *surface;
	struct wlr_keyboard *kb;

	if (session_is_locked())
		return;

	/* Raise client in stacking order if requested */
	if (c && lift) {
		if (!client_is_unmanaged(c))
			stack_client_append(c);
		else
			wlr_scene_node_raise_to_top(&c->scene->node);
	}

	if (c && client_surface(c) == old)
		return;

	if ((old_client_type = toplevel_from_wlr_surface(old, &old_c, &old_l)) == XDGShell) {
		struct wlr_xdg_popup *popup, *tmp;
		wl_list_for_each_safe(popup, tmp, &old_c->surface.xdg->popups, link)
			wlr_xdg_popup_destroy(popup);
	}

	/* Put the new client atop the focus stack and select its monitor */
	if (c && !client_is_unmanaged(c)) {
		/* Remove from current position in focus stack */
		foreach(elem, globalconf.stack) {
			if (*elem == c) {
				client_array_remove(&globalconf.stack, elem);
				break;
			}
		}
		/* Add to front of stack (most recent = index 0) */
		client_array_push(&globalconf.stack, c);

		selmon = c->mon;
		/* Clear urgent flag via proper API to emit property::urgent signal */
		luaA_object_push(globalconf_L, c);
		client_set_urgent(globalconf_L, -1, false);
		lua_pop(globalconf_L, 1);

		/* Don't change border color if there is an exclusive focus or we are
		 * handling a drag operation */
		if (!exclusive_focus && !seat->drag)
			client_set_border_color(c, get_focuscolor());
	}

	/* Deactivate old client if focus is changing */
	if (old && (!c || client_surface(c) != old)) {
		/* If an overlay is focused, don't focus or activate the client,
		 * but only update its position in the focus stack to render its border with focuscolor
		 * and focus it after the overlay is closed. */
		if (old_client_type == LayerShell && wlr_scene_node_coords(
					&old_l->scene->node, &unused_lx, &unused_ly)
				&& old_l->layer_surface->current.layer >= ZWLR_LAYER_SHELL_V1_LAYER_TOP) {
			return;
		} else if (old_c && old_c == exclusive_focus && client_wants_focus(old_c)) {
			return;
		} else if (old_c && !client_is_unmanaged(old_c)) {
			/* Only do protocol-level deactivation if new client doesn't want focus.
			 * Skipping this avoids issues with winecfg and similar clients. */
			if (!c || !client_wants_focus(c)) {
				client_activate_surface(old, 0);
				if (old_c->toplevel_handle)
					wlr_foreign_toplevel_handle_v1_set_activated(old_c->toplevel_handle, false);
			}
		}
	}

	/* Unfocus old client from globalconf (AwesomeWM pattern) - this emits proper signals */
	if (c && globalconf.focus.client && globalconf.focus.client != c &&
	    !client_is_unmanaged(globalconf.focus.client)) {
		client_set_border_color(globalconf.focus.client, get_bordercolor());
		luaA_object_push(globalconf_L, globalconf.focus.client);
		lua_pushboolean(globalconf_L, false);
		luaA_object_emit_signal(globalconf_L, -2, "property::active", 1);
		luaA_object_emit_signal(globalconf_L, -1, "unfocus", 0);
		lua_pop(globalconf_L, 1);
		luaA_emit_signal_global("client::unfocus");
	}
	printstatus();

	if (!c) {
		/* With no client, all we have left is to clear focus (deferred pattern) */
		globalconf.focus.client = NULL;
		globalconf.focus.need_update = true;
		stack_windows();
		return;
	}

	/* Change cursor surface */
	motionnotify(0, NULL, 0, 0, 0, 0);

	/* Set pending focus change for AwesomeWM compatibility (Lua code may check this) */
	globalconf.focus.client = c;
	globalconf.focus.need_update = true;

	/* Trigger stack refresh: client_layer_translator() depends on which
	 * client has focus (e.g., fullscreen clients only get LyrFS when
	 * focused or when the focused client is on a different screen). */
	stack_windows();

	/* Activate the new client */
	client_activate_surface(client_surface(c), 1);

	if (c->toplevel_handle)
		wlr_foreign_toplevel_handle_v1_set_activated(c->toplevel_handle, true);

	/* CRITICAL: Apply keyboard focus IMMEDIATELY while surface is valid (not deferred)
	 * AwesomeWM defers this, but Wayland surface pointers can become invalid by the time
	 * client_focus_refresh() runs. We must apply focus now. */
	surface = client_surface(c);

	/* Check if surface is ready for keyboard input.
	 * For XWayland clients, wlr_surface->mapped may be false even when the XWayland
	 * map event has fired. We use c->scene as the indicator that mapnotify() has
	 * processed this client and it's ready for input. */
	int surface_ready;
#ifdef XWAYLAND
	if (c->client_type == X11) {
		surface_ready = (surface && c->scene != NULL);
	} else
#endif
	{
		surface_ready = (surface && surface->mapped);
	}

	if (surface_ready) {
#ifdef XWAYLAND
		/* Sway pattern: inform XWayland of the active seat on every focus
		 * change to an X11 client. Required for proper keyboard delivery. */
		if (c->client_type == X11)
			wlr_xwayland_set_seat(xwayland, seat);
#endif
		kb = wlr_seat_get_keyboard(seat);
		if (kb) {
			wlr_seat_keyboard_notify_enter(seat, surface,
			                                kb->keycodes,
			                                kb->num_keycodes,
			                                &kb->modifiers);
		} else {
			/* Send keyboard enter even without a keyboard device (Sway pattern).
			 * This ensures the surface knows it has keyboard focus. */
			wlr_seat_keyboard_notify_enter(seat, surface, NULL, 0, NULL);
		}
		/* Update pointer constraint for newly focused surface.
		 * Games like Minecraft need the constraint to follow keyboard focus. */
		cursorconstrain(wlr_pointer_constraints_v1_constraint_for_surface(
			pointer_constraints, surface, seat));
	}

	/* Emit focus signals (AwesomeWM pattern)
	 * CRITICAL: Must emit both property::active AND object-level "focus" signal.
	 * The awful.client.focus.history module connects to "focus" signal to track
	 * focus history. Without this, focus.history.list remains empty. */
	if (!client_is_unmanaged(c)) {
		luaA_object_push(globalconf_L, c);
		lua_pushboolean(globalconf_L, true);
		luaA_object_emit_signal(globalconf_L, -2, "property::active", 1);
		/* Emit object-level "focus" signal - triggers focus history tracking */
		luaA_object_emit_signal(globalconf_L, -1, "focus", 0);
		lua_pop(globalconf_L, 1);
	}

	luaA_emit_signal_global("client::focus");

	/* Refresh stacking order (affects fullscreen layer) */
	stack_refresh();
}

void
focusmon(const Arg *arg)
{
	int i = 0, nmons = wl_list_length(&mons);
	if (nmons) {
		do /* don't switch to disabled mons */
			selmon = dirtomon(arg->i);
		while (!selmon->wlr_output->enabled && i++ < nmons);
	}
	focus_restore(selmon);
}

/* We probably should change the name of this: it sounds like it
 * will focus the topmost client of this mon, when actually will
 * only return that client */
Client *
focustop(Monitor *m)
{
	foreach(c, globalconf.stack) {
		if (client_on_selected_tags(*c) && (*c)->mon == m)
			return *c;
	}
	return NULL;
}

/* Single entry point for restoring focus after something closed, unlocked,
 * or disconnected. Emits request::focus_restore on the screen so Lua can
 * pick the right client from focus history. Falls back to focustop() when
 * Lua is unavailable or doesn't handle it. */
void
focus_restore(Monitor *m)
{
	if (session_is_locked())
		return;

	if (!m)
		m = selmon;

	if (globalconf_L) {
		lua_State *L = globalconf_get_lua_State();
		screen_t *screen = luaA_screen_get_by_monitor(L, m);
		if (screen) {
			luaA_object_push(L, screen);
			luaA_object_emit_signal(L, -1, "request::focus_restore", 0);
			lua_pop(L, 1);
			/* If Lua set a focused client, we're done */
			if (globalconf.focus.client)
				return;
		}
	}

	/* Fallback: focus topmost client on the monitor */
	focusclient(focustop(m), 1);
}

void
fullscreennotify(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, request_fullscreen);
	int wants_fullscreen;

	/* Guard against stale XWayland client after client_unmanage() */
	if (c->client_type == X11 && c->window == XCB_NONE)
		return;

	/* Put client to the requested fullscreen output monitor, if set. However,
	 * it is possible that the client surface is not yet mapped. We need to
	 * guard against this, otherwise the fullscreen flag is going to be set,
	 * but not yet (and never) visually applied. We move the client to
	 * fullscreen_output in mapnotify(). */
	wants_fullscreen = client_wants_fullscreen(c);
	if (wants_fullscreen && c->client_type != X11 && client_surface(c)->mapped) {
		struct wlr_output *req_output = c->surface.xdg->toplevel->requested.fullscreen_output;
		Monitor *m = req_output ? req_output->data : NULL;
		if (m && m != c->mon)
			setmon(c, m, 0);
	}

	setfullscreen(c, wants_fullscreen);
}

/* Foreign toplevel management handlers - allow external tools like rofi
 * to list windows and request actions on them */
void
foreign_toplevel_request_activate(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, foreign_request_activate);

	/* Emit request::activate signal to Lua with switch_to_tag hint.
	 * This lets awful.permissions.activate handle tag switching when
	 * activating a window on a different tag (e.g., via rofi -show window). */
	lua_State *L = globalconf_get_lua_State();
	luaA_object_push(L, c);
	lua_pushstring(L, "foreign_toplevel");  /* context */
	lua_newtable(L);  /* hints table */
	lua_pushboolean(L, true);
	lua_setfield(L, -2, "switch_to_tag");
	lua_pushboolean(L, true);
	lua_setfield(L, -2, "raise");
	luaA_object_emit_signal(L, -3, "request::activate", 2);
	lua_pop(L, 1);
}

void
foreign_toplevel_request_close(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, foreign_request_close);
	client_send_close(c);
}

void
foreign_toplevel_request_fullscreen(struct wl_listener *listener, void *data)
{
	struct wlr_foreign_toplevel_handle_v1_fullscreen_event *event = data;
	Client *c = wl_container_of(listener, c, foreign_request_fullscreen);
	setfullscreen(c, event->fullscreen);
}

void
foreign_toplevel_request_maximize(struct wl_listener *listener, void *data)
{
	struct wlr_foreign_toplevel_handle_v1_maximized_event *event = data;
	Client *c = wl_container_of(listener, c, foreign_request_maximize);
	lua_State *L = globalconf_get_lua_State();
	luaA_object_push(L, c);
	client_set_maximized(L, -1, event->maximized);
	lua_pop(L, 1);
}

void
foreign_toplevel_request_minimize(struct wl_listener *listener, void *data)
{
	struct wlr_foreign_toplevel_handle_v1_minimized_event *event = data;
	Client *c = wl_container_of(listener, c, foreign_request_minimize);
	lua_State *L = globalconf_get_lua_State();
	luaA_object_push(L, c);
	client_set_minimized(L, -1, event->minimized);
	lua_pop(L, 1);
}

void
gpureset(struct wl_listener *listener, void *data)
{
	struct wlr_renderer *old_drw = drw;
	struct wlr_allocator *old_alloc = alloc;
	struct Monitor *m;
	if (!(drw = wlr_renderer_autocreate(backend)))
		die("couldn't recreate renderer");

	if (!(alloc = wlr_allocator_autocreate(backend, drw)))
		die("couldn't recreate allocator");

	wl_list_remove(&gpu_reset.link);
	wl_signal_add(&drw->events.lost, &gpu_reset);

	wlr_compositor_set_renderer(compositor, drw);

	wl_list_for_each(m, &mons, link) {
		wlr_output_init_render(m->wlr_output, alloc, drw);
	}

	wlr_allocator_destroy(old_alloc);
	wlr_renderer_destroy(old_drw);
}

void
handlesig(int signo)
{
	if (signo == SIGCHLD) {
		/* Write to pipe to wake up GLib main loop (AwesomeWM pattern).
		 * Child reaping is done in reap_children() callback. */
		if (sigchld_pipe[1] >= 0) {
			int res = write(sigchld_pipe[1], " ", 1);
			(void) res;  /* Ignore write errors in signal handler */
		}
	}
}

/** GLib unix-signal callback for SIGINT/SIGTERM. Runs in main-loop context, so
 * it can stop g_main_loop_run() cleanly. Routes through some_compositor_quit()
 * so every termination path (signals, Ctrl-Alt-Backspace, awesome.quit) shares
 * one implementation. Mirrors AwesomeWM's exit_on_signal. */
static gboolean
quit_on_signal(gpointer data)
{
	(void) data;
	some_compositor_quit();
	return G_SOURCE_CONTINUE;
}

/** GLib callback for SIGCHLD pipe (AwesomeWM pattern).
 * This is called when the SIGCHLD handler writes to the pipe.
 * We read from the pipe and reap all children with waitpid().
 */
static gboolean
reap_children(gint fd, GIOCondition condition, gpointer data)
{
	pid_t child;
	int status;
	char buffer[1024];
	ssize_t result;

	/* Read from pipe to clear it */
	result = read(sigchld_pipe[0], buffer, sizeof(buffer));
	if (result < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
		fprintf(stderr, "somewm: error reading from SIGCHLD pipe: %s\n",
		        strerror(errno));
	}

	/* Reap all exited children */
	while ((child = waitpid(-1, &status, WNOHANG)) > 0) {
		if (child == env_export_pid) {
			env_export_pid = -1;
			continue;
		}
		spawn_child_exited(child, status);
	}

	if (child < 0 && errno != ECHILD) {
		fprintf(stderr, "somewm: waitpid(-1) failed: %s\n", strerror(errno));
	}

	return TRUE;  /* Keep watching */
}

void
inputdevice(struct wl_listener *listener, void *data)
{
	/* This event is raised by the backend when a new input device becomes
	 * available. */
	struct wlr_input_device *device = data;

	switch (device->type) {
	case WLR_INPUT_DEVICE_KEYBOARD:
		createkeyboard(wlr_keyboard_from_input_device(device));
		break;
	case WLR_INPUT_DEVICE_POINTER:
		createpointer(wlr_pointer_from_input_device(device));
		break;
	case WLR_INPUT_DEVICE_SWITCH:
		createswitch(wlr_switch_from_input_device(device));
		break;
	case WLR_INPUT_DEVICE_TABLET:
		createtablet(wlr_tablet_from_input_device(device));
		break;
	case WLR_INPUT_DEVICE_TABLET_PAD:
		createtabletpad(wlr_tablet_pad_from_input_device(device));
		break;
	case WLR_INPUT_DEVICE_TOUCH:
		createtouch(wlr_touch_from_input_device(device));
		break;
	default:
		wlr_log(WLR_INFO,
			"[input] ignoring unsupported device type=%d name=%s",
			device->type,
			device->name ? device->name : "(unknown)");
		break;
	}

	/* Seat capabilities are constant; advertised once in setup(). */
}

/* ========== APPEARANCE HELPER FUNCTIONS ========== */
/* These functions read appearance settings from beautiful.* (Lua theme system)
 * with fallbacks to globalconf defaults. This achieves AwesomeWM compatibility:
 * themes can customize appearance without recompiling C code. */

/** Get border width from beautiful.border_width or globalconf default */
static unsigned int
get_border_width(void)
{
	lua_State *L = globalconf_get_lua_State();
	if (!L) return globalconf.appearance.border_width;

	/* Use require() to get beautiful module (it's typically local, not global) */
	lua_getglobal(L, "require");
	lua_pushstring(L, "beautiful");
	if (lua_pcall(L, 1, 1, 0) != 0) {
		lua_pop(L, 1);
		return globalconf.appearance.border_width;
	}
	if (lua_istable(L, -1)) {
		lua_getfield(L, -1, "border_width");
		if (lua_isnumber(L, -1)) {
			unsigned int val = lua_tointeger(L, -1);
			lua_pop(L, 2);
			return val;
		}
		lua_pop(L, 1);
	}
	lua_pop(L, 1);

	return globalconf.appearance.border_width;
}

/** Get focus color from beautiful.border_focus or globalconf default */
static const float *
get_focuscolor(void)
{
	/* TODO: Add beautiful.border_focus parsing (hex string to RGBA)
	 * For now, just return globalconf default */
	return globalconf.appearance.focuscolor;
}

/** Get border color from beautiful.border_normal or globalconf default */
static const float *
get_bordercolor(void)
{
	/* TODO: Add beautiful.border_normal parsing (hex string to RGBA)
	 * For now, just return globalconf default */
	return globalconf.appearance.bordercolor;
}

/** Get urgent color from beautiful.border_urgent or globalconf default */
static const float *
get_urgentcolor(void)
{
	/* TODO: Add beautiful.border_urgent parsing (hex string to RGBA)
	 * For now, just return globalconf default */
	return globalconf.appearance.urgentcolor;
}

/* ========== KEYBINDING SYSTEM ========== */

/* Forward declarations for AwesomeWM-compatible Lua keybinding system */
extern int luaA_key_check_and_emit(uint32_t mods, uint32_t keycode, xkb_keysym_t sym, xkb_keysym_t base_sym, bool is_keypress);
extern int luaA_client_key_check_and_emit(client_t *c, uint32_t mods, uint32_t keycode, xkb_keysym_t sym, xkb_keysym_t base_sym, bool is_keypress);

int
keybinding(uint32_t mods, uint32_t keycode, xkb_keysym_t sym, xkb_keysym_t base_sym, bool is_keypress)
{
	client_t *focused;
	struct wlr_surface *surface;
	extern Client *some_client_from_surface(struct wlr_surface *surface);

	/*
	 * Here we handle compositor keybindings. This is when the compositor is
	 * processing keys, rather than passing them on to the client for its own
	 * processing.
	 *
	 * AwesomeWM pattern: check client-specific keybindings first (they receive
	 * the client as argument), then check global keybindings.
	 */

	/* Get the client that has keyboard focus from the Wayland seat.
	 * This matches AwesomeWM's pattern of using the X11 event window
	 * (event.c:781: client_getbywin(ev->event)) rather than internal
	 * focus state. We don't modify globalconf.focus.client here to
	 * avoid emitting focus signals during keybinding dispatch. */
	surface = seat->keyboard_state.focused_surface;
	focused = surface ? some_client_from_surface(surface) : NULL;

	/* A focused surface with an active keyboard-shortcuts-inhibitor gets the
	 * keys instead of the Lua bindings. The hardcoded Ctrl-Alt bindings below
	 * stay available as an escape hatch. */
	if (shortcuts_inhibited())
		goto hardcoded;

	/* Check client-specific Lua key objects first (AwesomeWM pattern)
	 * Client keybindings pass the client as argument to the "press" or "release" signal */
	if (focused && luaA_client_key_check_and_emit(focused, CLEANMASK(mods), keycode, sym, base_sym, is_keypress))
		return 1;

	/* Check global Lua key objects (AwesomeWM pattern) */
	if (luaA_key_check_and_emit(CLEANMASK(mods), keycode, sym, base_sym, is_keypress))
		return 1;

hardcoded:
	/* Hardcoded VT switching (compositor-level, non-configurable)
	 * These are standard Linux keybindings that must work even if Lua crashes.
	 * VT switching allows recovering from compositor hangs/crashes via Ctrl-Alt-F2.
	 */
	if (CLEANMASK(mods) == (WLR_MODIFIER_CTRL|WLR_MODIFIER_ALT)) {
		/* Ctrl-Alt-Backspace: Terminate compositor
		 * Block during lock to prevent bypassing lockscreen */
		if (sym == XKB_KEY_Terminate_Server) {
			if (session_is_locked())
				return 1;
			/* Quits the GLib main loop; wl_display_terminate() alone is a
			 * no-op here since g_main_loop_run() is the primary loop. */
			some_compositor_quit();
			return 1;
		}
		/* Ctrl-Alt-F1..F12: Switch to VT 1-12
		 * Block during lock to prevent bypassing lockscreen */
		if (sym >= XKB_KEY_XF86Switch_VT_1 && sym <= XKB_KEY_XF86Switch_VT_12) {
			if (session_is_locked())
				return 1;
			unsigned int vt = sym - XKB_KEY_XF86Switch_VT_1 + 1;
			wlr_session_change_vt(session, vt);
			return 1;
		}
	}

	return 0;
}

void
keypress(struct wl_listener *listener, void *data)
{
	int i;
	uint32_t keycode;
	const xkb_keysym_t *syms;
	int nsyms;
	int handled = 0;
	uint32_t mods;
	xkb_keysym_t base_sym;
	/* This event is raised when a key is pressed or released. */
	KeyboardGroup *group = wl_container_of(listener, group, key);
	struct wlr_keyboard_key_event *event = data;

	/* Translate libinput keycode -> xkbcommon */
	keycode = event->keycode + 8;
	/* Get a list of keysyms based on the keymap for this keyboard */
	nsyms = xkb_state_key_get_syms(
			group->wlr_group->keyboard.xkb_state, keycode, &syms);

	mods = wlr_keyboard_get_modifiers(&group->wlr_group->keyboard);

	/* Get the base keysym (level 0, ignoring Shift/Lock modifiers).
	 * This is what the key produces without any modifiers applied.
	 * We use this for keybinding matching so that users can bind to
	 * "2" instead of "at" when using Shift+2. */
	base_sym = xkb_state_key_get_one_sym(
			group->wlr_group->keyboard.xkb_state, keycode);
	/* If Shift or Lock is active, get the unmodified keysym */
	if (mods & (WLR_MODIFIER_SHIFT | WLR_MODIFIER_CAPS)) {
		/* Get layout index (usually 0 for QWERTY) */
		xkb_layout_index_t layout = xkb_state_key_get_layout(
				group->wlr_group->keyboard.xkb_state, keycode);
		/* Get level 0 (base) keysym for this layout */
		const xkb_keysym_t *base_syms;
		int n = xkb_keymap_key_get_syms_by_level(
				group->wlr_group->keyboard.keymap, keycode, layout, 0, &base_syms);
		if (n > 0)
			base_sym = base_syms[0];
	}

	wlr_idle_notifier_v1_notify_activity(idle_notifier, seat);
	some_notify_activity();

	/* Check if keygrabber is active - if so, route event to Lua callback.
	 * Note: Keygrabber is allowed when Lua-locked (for lock screen password input)
	 * but NOT when externally locked (session-lock-v1 protocol handles that). */
	if (!locked && some_keygrabber_is_running()) {
		bool is_press = event->state == WL_KEYBOARD_KEY_STATE_PRESSED;
		/* Route to keygrabber callback */
		if (some_keygrabber_handle_key(keycode, group->wlr_group->keyboard.xkb_state, is_press)) {
			/* Only disable key repeat for press events */
			if (is_press) {
				group->nsyms = 0;
				wl_event_source_timer_update(group->key_repeat_source, 0);
			}
			return;
		}
	}

	/* On _press_ if there is no active screen locker,
	 * attempt to process a compositor keybinding.
	 * Block for both ext-session-lock-v1 (locked) and Lua lock (some_is_lua_locked). */
	if (!session_is_locked()) {
		bool is_keypress = event->state == WL_KEYBOARD_KEY_STATE_PRESSED;
		for (i = 0; i < nsyms; i++) {
			bool binding_handled = keybinding(mods, keycode, syms[i], base_sym, is_keypress);
			if (is_keypress)
				handled = binding_handled || handled;
		}
	}

	if (handled && group->wlr_group->keyboard.repeat_info.delay > 0) {
		group->mods = mods;
		group->keycode = keycode;
		group->keysyms = syms;
		group->nsyms = nsyms;
		group->base_sym = base_sym;
		wl_event_source_timer_update(group->key_repeat_source,
				group->wlr_group->keyboard.repeat_info.delay);
	} else {
		group->nsyms = 0;
		wl_event_source_timer_update(group->key_repeat_source, 0);
	}

	if (handled)
		return;

	/* Don't pass keys to clients when Lua-locked (focus is cleared anyway,
	 * but this is a safety check) */
	if (some_is_lua_locked())
		return;

	wlr_seat_set_keyboard(seat, &group->wlr_group->keyboard);
	/* Pass unhandled keycodes along to the client. */
	wlr_seat_keyboard_notify_key(seat, event->time_msec,
			event->keycode, event->state);
}

void
keypressmod(struct wl_listener *listener, void *data)
{
	/* This event is raised when a modifier key, such as shift or alt, is
	 * pressed. We simply communicate this to the client. */
	KeyboardGroup *group = wl_container_of(listener, group, modifiers);
	xkb_layout_index_t current_group;

	wlr_seat_set_keyboard(seat, &group->wlr_group->keyboard);
	/* Send modifiers to the client. */
	wlr_seat_keyboard_notify_modifiers(seat,
			&group->wlr_group->keyboard.modifiers);

	/* Check for layout group change (e.g., from Alt+Shift toggle) */
	current_group = xkb_state_serialize_layout(
		group->wlr_group->keyboard.xkb_state,
		XKB_STATE_LAYOUT_EFFECTIVE);

	if (current_group != globalconf.xkb.last_group) {
		globalconf.xkb.last_group = current_group;
		xkb_schedule_group_changed();
	}
}

int
keyrepeat(void *data)
{
	KeyboardGroup *group = data;
	int i;
	if (!group->nsyms || group->wlr_group->keyboard.repeat_info.rate <= 0)
		return 0;

	/* Block key repeat during lock or hot-reload so compositor keybindings
	 * do not fire behind the lockscreen or re-trigger across a state rebuild. */
	if (session_is_locked() || globalconf.hot_reload_in_progress) {
		group->nsyms = 0;
		return 0;
	}

	/* If a keygrabber started after the initial press (e.g. a keybinding
	 * handler opened a launcher and installed an awful.keygrabber), stop
	 * repeating the compositor binding. The grabber now owns the keyboard
	 * and re-firing the binding that started it causes flicker for
	 * toggle-style keybindings that alternate state at the repeat rate.
	 * Mirrors the guard in keypress() above. */
	if (!locked && some_keygrabber_is_running()) {
		group->nsyms = 0;
		return 0;
	}

	wl_event_source_timer_update(group->key_repeat_source,
			1000 / group->wlr_group->keyboard.repeat_info.rate);

	for (i = 0; i < group->nsyms; i++)
		/* Hardcode is_keypress = true for the keybinding() call since
		 * keyrepeat really only matters for key down condition */
		keybinding(group->mods, group->keycode, group->keysyms[i], group->base_sym, true);

	return 0;
}

/* Disarm key repeat on every live keyboard group (physical and virtual).
 * Called before a Lua state rebuild or keymap swap because key_repeat_source
 * outlives hot-reload and group->keysyms borrows into the current xkb_keymap. */
void
input_cancel_key_repeat(void)
{
	KeyboardGroup *group;

	wl_list_for_each(group, &keyboard_groups, link) {
		group->nsyms = 0;
		wl_event_source_timer_update(group->key_repeat_source, 0);
	}
}

void
killclient(const Arg *arg)
{
	Client *sel = focustop(selmon);
	if (sel)
		client_send_close(sel);
}

void
locksession(struct wl_listener *listener, void *data)
{
	struct wlr_session_lock_v1 *session_lock = data;
	SessionLock *lock;
	if (cur_lock) {
		wlr_session_lock_v1_destroy(session_lock);
		return;
	}
	/* EDGE-3: Reject ext-session-lock when Lua lock is active */
	if (some_is_lua_locked()) {
		fprintf(stderr, "somewm: ext-session-lock rejected while Lua lock is active\n");
		wlr_session_lock_v1_destroy(session_lock);
		return;
	}
	wlr_scene_node_set_enabled(&locked_bg->node, 1);
	lock = session_lock->data = ecalloc(1, sizeof(*lock));
	focusclient(NULL, 0);

	lock->scene = wlr_scene_tree_create(layers[LyrBlock]);
	cur_lock = lock->lock = session_lock;
	locked = 1;

	LISTEN(&session_lock->events.new_surface, &lock->new_surface, createlocksurface);
	LISTEN(&session_lock->events.destroy, &lock->destroy, destroysessionlock);
	LISTEN(&session_lock->events.unlock, &lock->unlock, unlocksession);

	wlr_session_lock_v1_send_locked(session_lock);
}

static void
cursor_to_client_coordinates(Client *client, double *sx, double *sy) {
	double bw = client->bw;
	/* The content surface is offset inside the frame by border + titlebars, so
	 * content-local coordinates must subtract the titlebars too, not just the
	 * border. Without this the values stay positive over a titlebar and leak onto
	 * the client's top content rows; with it they go negative there (= pointer not
	 * in content). Fullscreen has no titlebars. */
	int tl = client->fullscreen ? 0 : client->titlebar[CLIENT_TITLEBAR_LEFT].size;
	int tt = client->fullscreen ? 0 : client->titlebar[CLIENT_TITLEBAR_TOP].size;
	*sx = cursor->x - (client->geometry.x + bw + tl);
	*sy = cursor->y - (client->geometry.y + bw + tt);
}

static struct wl_event_source *pending_flush_source;

static void
flush_clients_idle(void *data)
{
	struct wl_display *display = data;
	pending_flush_source = NULL;
	wl_display_flush_clients(display);
}

/* Defer the flush out of the signal-emit stack. Flushing synchronously from
 * mapnotify can re-enter wl_client_destroy() for a hung-up peer and tear down
 * the surface whose events.map signal is still being emitted (issue #530).
 * Repeated calls in one dispatch cycle coalesce into a single idle source.
 * Delivery timing is preserved by some_glib_poll(), which flushes every client
 * before each g_poll, so the configure still ships before the client composites
 * a frame at the old geometry; the idle is a backstop that fires at the end of
 * the next wl_event_loop_dispatch. */
void
schedule_flush_clients(struct wl_display *display)
{
	if (pending_flush_source != NULL)
		return;
	struct wl_event_loop *loop = wl_display_get_event_loop(display);
	pending_flush_source = wl_event_loop_add_idle(loop, flush_clients_idle, display);
}

void
mapnotify(struct wl_listener *listener, void *data)
{
	/* Called when the surface is mapped, or ready to display on-screen. */
	Client *p = NULL;
	Client *w, *c = wl_container_of(listener, c, map);
	Monitor *m;
	int i;
	lua_State *L;
	tag_t *tag;

	/* Create scene tree for this client and its border */
	c->scene = wlr_scene_tree_create(layers[LyrTile]);
	/* Enabled later by a call to arrange() */
	wlr_scene_node_set_enabled(&c->scene->node, client_is_unmanaged(c));
	c->scene_surface = c->client_type == XDGShell
			? wlr_scene_xdg_surface_create(c->scene, c->surface.xdg)
			: wlr_scene_subsurface_tree_create(c->scene, client_surface(c));

	/* Handle scene surface creation failure (can happen with XWayland/Electron apps) */
	if (!c->scene_surface) {
		warn("Failed to create scene surface for client (type=%d)", c->client_type);
		client_scene_node_destroy(c);
		assert(client_surface(c)->data == NULL);
		return;
	}

	/* Dedicated popup-parenting tree: tracks scene_surface's offset (see
	 * the position update alongside it below) but, unlike scene_surface,
	 * is never passed to wlr_scene_subsurface_tree_set_clip(). Context
	 * menus routinely extend beyond the parent's own content bounds, so
	 * parenting them on the clipped node would crop them (mirrors
	 * LayerSurface::popups, which has the same exemption). */
	c->popups = wlr_scene_tree_create(c->scene);

	/* Popups (context menus, dropdowns) are parented via this surface's
	 * data pointer (see commitpopup()). Point it at popups, not
	 * scene_surface: scene_surface is offset by (bw + titlebar) from
	 * scene same as popups is, but scene_surface also carries the
	 * client's content clip, which would crop any popup parented there. */
	client_surface(c)->data = c->popups;

	client_set_node_data(c, c);

	/* Register commit listener AFTER wlr_scene_xdg_surface_create() so our listener
	 * fires AFTER wlroots' internal surface_reconfigure() which resets opacity to 1.0.
	 * This allows our compositor-controlled opacity to take effect.
	 * Only for XDG clients - commitnotify references XDG-specific fields.
	 * XWayland uses configurex11 for resize, not commits. */
	if (c->client_type == XDGShell) {
		LISTEN(&client_surface(c)->events.commit, &c->commit, commitnotify);
	}

	client_get_geometry(c, &c->geometry);

#ifdef XWAYLAND
	/* Re-manage XWayland clients that were previously unmapped (e.g., Discord
	 * close-to-tray then re-open).  client_unmanage(UNMAP) removed the client
	 * from arrays and invalidated window, but kept the Lua reference alive.
	 * Restore the client to a manageable state before proceeding. */
	if (c->client_type == X11 && c->window == XCB_NONE) {
		if (c->unmapped_link.next) {
			wl_list_remove(&c->unmapped_link);
			c->unmapped_link.next = c->unmapped_link.prev = NULL;
		}
		c->window = c->surface.xwayland->window_id;
		c->bw = client_is_unmanaged(c) ? 0 : get_border_width();
		client_array_push(&globalconf.clients, c);
		stack_client_push(c);
		luaA_class_emit_signal(globalconf_get_lua_State(),
			&client_class, "list", 0);
	}
#endif

	/* Handle unmanaged clients first so we can return prior create borders */
	if (client_is_unmanaged(c)) {
		/* Unmanaged (override_redirect) X11 surfaces bypass the window
		 * manager and must display above all managed windows. Place
		 * them in LyrOverlay to match X11 semantics; LyrBlock (session
		 * lock) still covers them. stack_refresh() skips unmanaged
		 * clients so this placement is preserved. */
		wlr_scene_node_reparent(&c->scene->node, layers[LyrOverlay]);
		wlr_scene_node_set_position(&c->scene->node, c->geometry.x, c->geometry.y);
		client_set_size(c, c->geometry.width, c->geometry.height);
		if (client_wants_focus(c)) {
			focusclient(c, 1);
			exclusive_focus = c;
		}
		goto unset_fullscreen;
	}

	for (i = 0; i < 4; i++)
		c->border[i] = wlr_scene_rect_create(c->scene, 0, 0,
				c->urgent ? get_urgentcolor() : get_bordercolor());
	client_set_node_data(c, c);

	/* Shadow is lazily created by apply_geometry_to_wlroots() on the first
	 * refresh cycle after the map */

	/* Create foreign toplevel handle for external tools (rofi, taskbars, etc.) */
	if (foreign_toplevel_mgr) {
		c->toplevel_handle = wlr_foreign_toplevel_handle_v1_create(foreign_toplevel_mgr);
		if (c->toplevel_handle) {
			const char *title = client_get_title(c);
			const char *app_id = client_get_appid(c);
			if (title)
				wlr_foreign_toplevel_handle_v1_set_title(c->toplevel_handle, title);
			if (app_id)
				wlr_foreign_toplevel_handle_v1_set_app_id(c->toplevel_handle, app_id);
			wlr_foreign_toplevel_handle_v1_set_maximized(c->toplevel_handle, c->maximized);
			wlr_foreign_toplevel_handle_v1_set_minimized(c->toplevel_handle, c->minimized);
			wlr_foreign_toplevel_handle_v1_set_fullscreen(c->toplevel_handle, c->fullscreen);
			if (c->mon && c->mon->wlr_output)
				wlr_foreign_toplevel_handle_v1_output_enter(c->toplevel_handle, c->mon->wlr_output);
			LISTEN(&c->toplevel_handle->events.request_activate, &c->foreign_request_activate, foreign_toplevel_request_activate);
			LISTEN(&c->toplevel_handle->events.request_close, &c->foreign_request_close, foreign_toplevel_request_close);
			LISTEN(&c->toplevel_handle->events.request_fullscreen, &c->foreign_request_fullscreen, foreign_toplevel_request_fullscreen);
			LISTEN(&c->toplevel_handle->events.request_maximize, &c->foreign_request_maximize, foreign_toplevel_request_maximize);
			LISTEN(&c->toplevel_handle->events.request_minimize, &c->foreign_request_minimize, foreign_toplevel_request_minimize);
		}
	}

	/* Client was already added to arrays in createnotify() (matches AwesomeWM pattern)
	 * No need to add again here - doing so would create duplicates */

	/* Set initial monitor, tags, floating status, and focus:
	 * we always consider floating, clients that have parent and thus
	 * we set the same tags and monitor as its parent.
	 * If there is no parent, apply rules */
	if ((p = client_get_parent(c))) {

		/* Fetch initial properties using new property system.
		 * This calls client_set_*() which emits property::* signals on the client object.
		 * Both Wayland and XWayland use proper signal emission now. */
		if (c->client_type == XDGShell) {
			property_register_wayland_listeners(c);
		}
#ifdef XWAYLAND
		else {
			property_update_xwayland_properties(c);
		}
#endif

		/* Wayland transient windows should be treated as dialogs.
		 * XDG shell doesn't have explicit window type hints like X11's _NET_WM_WINDOW_TYPE,
		 * so we infer dialog type from the transient_for relationship.
		 * This makes Lua's update_implicitly_floating() detect them as floating,
		 * allowing user placement code in request::manage to work correctly. */
		c->type = WINDOW_TYPE_DIALOG;

		/* Set transient_for so Lua code can access c.transient_for property.
		 * This is needed for placement rules like awful.placement.centered(c, {parent = c.transient_for}) */
		L = globalconf_get_lua_State();
		luaA_object_push(L, c);
		client_set_transient_for(L, -1, p);
		lua_pop(L, 1);

		/* Copy tags from parent client (array-based)
		 * Note: Floating is managed by Lua property system now.
		 * Transient/dialog windows are detected via update_implicitly_floating() */

		/* Tag child with all tags that parent is tagged with */
		for (i = 0; i < globalconf.tags.len; i++) {
			tag = globalconf.tags.tab[i];
			if (is_client_tagged(p, tag)) {
				luaA_object_push(L, tag);
				tag_client(L, c);
			}
		}

		/* c->tags removed - tags managed by arrays */

		/* Set monitor (setmon will handle resize, arrange, etc.) */
		setmon(c, p->mon, 0);

		/* Emit property and manage signals for transient clients too.
		 * This is needed for Lua rules and placement code to work. */
		luaA_object_push(L, c);
		luaA_object_emit_signal(L, -1, "property::x", 0);
		luaA_object_emit_signal(L, -1, "property::y", 0);
		luaA_object_emit_signal(L, -1, "property::width", 0);
		luaA_object_emit_signal(L, -1, "property::height", 0);
		luaA_object_emit_signal(L, -1, "property::geometry", 0);
		luaA_object_emit_signal(L, -1, "property::type", 0);

		lua_pushstring(L, "new");
		lua_newtable(L);
		luaA_object_emit_signal(L, -3, "request::manage", 2);
		luaA_object_emit_signal(L, -1, "manage", 0);
		lua_pop(L, 1);

		/* Apply geometry BEFORE enabling scene node to send configure event.
		 * Fixes Firefox tiling issue (#10).
		 * Reset c->resize to force re-send configure even if setmon()->resize()
		 * already sent one (unflushed). The flush is deferred (see
		 * schedule_flush_clients). */
		c->resize = 0;
		apply_geometry_to_wlroots(c);
		schedule_flush_clients(dpy);

		/* Enable scene node for transient client */
		if (client_on_selected_tags(c)) {
			wlr_scene_node_set_enabled(&c->scene->node, true);
		}
	} else {
		Monitor *target_mon;
		screen_t *target_screen;

		/* Apply rules via Lua awful.rules system (AwesomeWM pattern) */
		L = globalconf_get_lua_State();

		/* Fetch initial properties using new property system.
		 * This calls client_set_*() which emits property::* signals on the client object.
		 * Both Wayland and XWayland use proper signal emission now. */
		if (c->client_type == XDGShell) {
			property_register_wayland_listeners(c);
		}
#ifdef XWAYLAND
		else {
			property_update_xwayland_properties(c);
		}
#endif

		/* Initialize the window type after property fetch.
		 * For native Wayland clients, infer dialog-like float types from the XDG
		 * parent/size constraints so Lua can treat them as implicitly floating.
		 * For XWayland clients, keep the type established by X11 properties. */
		if (c->client_type == XDGShell)
			c->type = client_is_float_type(c) ? WINDOW_TYPE_DIALOG : WINDOW_TYPE_NORMAL;

		/* Determine target monitor (but don't set c->mon yet - setmon() needs to do that) */
		target_mon = xytomon(c->geometry.x, c->geometry.y);
		if (!target_mon)
			target_mon = selmon;
		target_screen = luaA_screen_get_by_monitor(L, target_mon);

		/* Set default tags BEFORE emitting manage signal (AwesomeWM pattern)
		 * Tag client with all currently selected tags on the target monitor.
		 * Lua rules can then modify this via tag_client()/untag_client() calls. */
		for (i = 0; i < globalconf.tags.len; i++) {
			tag = globalconf.tags.tab[i];
			/* Check if tag is selected using array system */
			if (tag->selected && tag_get_screen(L, tag) == target_screen) {
				/* Push tag to Lua stack */
				luaA_object_push(L, tag);
				/* Tag the client (pops tag from stack, takes reference) */
				tag_client(L, c);
			}
		}

		/* c->tags removed - tags managed by arrays */

		/* Set the client's monitor BEFORE emitting signals (matches AwesomeWM line 2206).
		 * This ensures the client has a screen when signal handlers run. */
		target_mon = c->mon ? c->mon : xytomon(c->geometry.x, c->geometry.y);
		/* Assume fullscreen_output was set. In fullscreennotify() we guarded
		 * against client surface not being mapped yet. Move the by now
		 * fullscreen client to the right output now. */
		if (c->fullscreen && c->client_type != X11) {
			struct wlr_output *req_output = c->surface.xdg->toplevel->requested.fullscreen_output;
			if (req_output && req_output->data)
				target_mon = req_output->data;
		}
		if (!target_mon)
			target_mon = selmon;
		setmon(c, target_mon, 0);

		/* Push client to Lua stack for signal emission */
		luaA_object_push(L, c);

		/* Emit property signals (matches AwesomeWM client_manage lines 2215-2228)
		 * These notify Lua code that initial client properties are set */
		luaA_object_emit_signal(L, -1, "property::x", 0);
		luaA_object_emit_signal(L, -1, "property::y", 0);
		luaA_object_emit_signal(L, -1, "property::width", 0);
		luaA_object_emit_signal(L, -1, "property::height", 0);
		luaA_object_emit_signal(L, -1, "property::window", 0);
		luaA_object_emit_signal(L, -1, "property::geometry", 0);
		luaA_object_emit_signal(L, -1, "property::size_hints_honor", 0);
		luaA_object_emit_signal(L, -1, "property::type", 0);

		/* Emit request::manage with context and hints (matches AwesomeWM line 2278)
		 * This is the modern AwesomeWM signal for client management */
		lua_pushstring(L, "new");  /* context */
		lua_newtable(L);            /* hints table (empty for now) */
		luaA_object_emit_signal(L, -3, "request::manage", 2);

		/* Emit legacy "manage" signal for backwards compatibility (matches AwesomeWM line 2281)
		 * Note: AwesomeWM comment says "TODO v6: remove this" */
		luaA_object_emit_signal(L, -1, "manage", 0);

#ifdef XWAYLAND
		/* For XWayland clients, emit request::activate to grant focus.
		 * Native Wayland clients use XDG activation protocol which triggers
		 * the urgent() handler. X11 clients don't have this mechanism, so
		 * we emit the signal here when they first map.
		 * This matches AwesomeWM behavior where new windows get focus. */
		if (c->client_type == X11) {
			/* Activate the XWayland surface BEFORE emitting request::activate.
			 * This initializes the XWayland machinery so keyboard focus can be set.
			 * Without this, the first XWayland client in a session won't get focus
			 * because the XWayland subsystem isn't "primed" yet. */
			wlr_xwayland_surface_activate(c->surface.xwayland, 1);

			lua_pushstring(L, "xwayland_map");  /* context */
			lua_newtable(L);  /* hints table */
			lua_pushboolean(L, true);
			lua_setfield(L, -2, "raise");
			luaA_object_emit_signal(L, -3, "request::activate", 2);
		}
#endif

		/* Pop client from Lua stack */
		lua_pop(L, 1);

		/* Force-run deferred layout arrange before applying geometry.
		 * awful.layout.arrange() (triggered by manage signals above) queues
		 * itself via timer.delayed_call(). Without running it now, c->geometry
		 * still holds the client's requested size (e.g. Firefox's saved 800x600)
		 * instead of the tiled geometry. The "refresh" signal triggers
		 * timer.run_delayed_calls_now() which executes the deferred arrange,
		 * updating c->geometry to the correct tiled dimensions.
		 * In X11/AwesomeWM this isn't needed because the WM sends ConfigureNotify
		 * before mapping. In Wayland, the client commits first, so we must
		 * ensure the tiled geometry is computed before we flush the configure. */
		luaA_emit_refresh();

		/* Apply geometry BEFORE enabling scene node to send configure event.
		 * Without this, client may render a frame at wrong size before receiving
		 * the tiled geometry configure event. Fixes Firefox tiling issue (#10).
		 * Reset c->resize to force re-send configure even if setmon()->resize()
		 * already sent one (unflushed). This ensures the configure is flushed
		 * before we enable the scene node. */
		c->resize = 0;
		apply_geometry_to_wlroots(c);

		/* Flush configure event to client so it receives the tiled geometry
		 * before we make it visible. The flush is deferred (see
		 * schedule_flush_clients). */
		schedule_flush_clients(dpy);

		/* Enable scene node for new client if on selected tags (Wayland-specific).
		 * Unlike AwesomeWM, we don't call arrange() here - that's triggered by Lua signals.
		 * We only need to make the client visible in the scene graph.
		 * AwesomeWM's client_manage() (objects/client.c:2278-2294) does NOT call arrange()
		 * after request::manage - layout is handled by the Lua signal system.
		 * Calling arrange() here would overwrite geometry set by Lua placement code. */
		if (client_on_selected_tags(c)) {
			wlr_scene_node_set_enabled(&c->scene->node, true);
		}
	}
	printstatus();

	/* Ensure keyboard focus is delivered now that the surface is mapped.
	 * focusclient() may have been called earlier (from Lua rules) when the
	 * surface wasn't ready yet, so keyboard enter was skipped. Re-send it
	 * now. This fixes games and clients that appear focused but don't
	 * receive keyboard input. */
	if (globalconf.focus.client == c && client_surface(c)) {
		/* Use same surface_ready logic as focusclient(): for XWayland
		 * clients, surface->mapped may be false even after map event,
		 * so check c->scene instead. */
		int ready;
#ifdef XWAYLAND
		if (c->client_type == X11)
			ready = (c->scene != NULL);
		else
#endif
			ready = client_surface(c)->mapped;
		if (ready && seat->keyboard_state.focused_surface != client_surface(c)) {
#ifdef XWAYLAND
			if (c->client_type == X11)
				wlr_xwayland_set_seat(xwayland, seat);
#endif
			struct wlr_keyboard *kb = wlr_seat_get_keyboard(seat);
			if (kb) {
				wlr_seat_keyboard_notify_enter(seat, client_surface(c),
					kb->keycodes, kb->num_keycodes, &kb->modifiers);
			} else {
				wlr_seat_keyboard_notify_enter(seat, client_surface(c),
					NULL, 0, NULL);
			}
		}
	}

unset_fullscreen:
	m = c->mon ? c->mon : xytomon(c->geometry.x, c->geometry.y);
	foreach(client, globalconf.clients) {
		w = *client;
		/* Use array-based tag overlap check */
		if (w != c && w != p && w->fullscreen && m == w->mon && clients_share_tags(w, c))
			setfullscreen(w, 0);
	}

	luaA_emit_signal_global("client::map");

	/* If the cursor is over this new client's CONTENT, set pointer focus directly.
	 * Don't use motionnotify(0,...) because xytonode may not find the surface yet
	 * (buffer not committed) and would CLEAR pointer focus instead.
	 * Gate on the content rect (geometry inset by border + titlebars), not the
	 * full geometry: granting focus while the cursor is over the titlebar would
	 * deliver a bogus coordinate to the client (issue: titlebar event
	 * propagation). */
	if (client_surface(c) && client_surface(c)->mapped) {
		int tl = c->fullscreen ? 0 : c->titlebar[CLIENT_TITLEBAR_LEFT].size;
		int tt = c->fullscreen ? 0 : c->titlebar[CLIENT_TITLEBAR_TOP].size;
		int tr = c->fullscreen ? 0 : c->titlebar[CLIENT_TITLEBAR_RIGHT].size;
		int tb = c->fullscreen ? 0 : c->titlebar[CLIENT_TITLEBAR_BOTTOM].size;
		int x0 = c->geometry.x + (int)c->bw + tl;
		int y0 = c->geometry.y + (int)c->bw + tt;
		int x1 = c->geometry.x + (int)c->bw + c->geometry.width  - tr;
		int y1 = c->geometry.y + (int)c->bw + c->geometry.height - tb;
		if (cursor->x >= x0 && cursor->x < x1 && cursor->y >= y0 && cursor->y < y1) {
			double sx, sy;
			cursor_to_client_coordinates(c, &sx, &sy);
			pointerfocus(c, client_surface(c), sx, sy, 0);
		}
	}
}

void
maximizenotify(struct wl_listener *listener, void *data)
{
	/* This event is raised when a client would like to maximize itself,
	 * typically because the user clicked on the maximize button on
	 * client-side decorations. somewm doesn't support maximization, but
	 * to conform to xdg-shell protocol we still must send a configure.
	 * Since xdg-shell protocol v5 we should ignore request of unsupported
	 * capabilities, just schedule a empty configure when the client uses <5
	 * protocol version
	 * wlr_xdg_surface_schedule_configure() is used to send an empty reply. */
	Client *c = wl_container_of(listener, c, maximize);
	if (c->surface.xdg->initialized
			&& wl_resource_get_version(c->surface.xdg->toplevel->resource)
					< XDG_TOPLEVEL_WM_CAPABILITIES_SINCE_VERSION)
		wlr_xdg_surface_schedule_configure(c->surface.xdg);
}

void
motionabsolute(struct wl_listener *listener, void *data)
{
	/* This event is forwarded by the cursor when a pointer emits an _absolute_
	 * motion event, from 0..1 on each axis. This happens, for example, when
	 * wlroots is running under a Wayland window rather than KMS+DRM, and you
	 * move the mouse over the window. You could enter the window from any edge,
	 * so we have to warp the mouse there. Also, some hardware emits these events. */
	struct wlr_pointer_motion_absolute_event *event = data;
	double lx, ly, dx, dy;

	if (!event->time_msec) /* this is 0 with virtual pointers */
		wlr_cursor_warp_absolute(cursor, &event->pointer->base, event->x, event->y);

	wlr_cursor_absolute_to_layout_coords(cursor, &event->pointer->base, event->x, event->y, &lx, &ly);
	dx = lx - cursor->x;
	dy = ly - cursor->y;
	motionnotify(event->time_msec, &event->pointer->base, dx, dy, dx, dy);
}

/* Helper function to emit mouse::leave on the object that previously had the mouse.
 * Also clears drawable_under_mouse tracking to emit leave on the drawable. */
static void
mouse_emit_leave(lua_State *L)
{
	if (globalconf.mouse_under.type == UNDER_CLIENT) {
		client_t *c = globalconf.mouse_under.ptr.client;
		luaA_object_push(L, c);
		luaA_object_emit_signal(L, -1, "mouse::leave", 0);
		lua_pop(L, 1);
	} else if (globalconf.mouse_under.type == UNDER_DRAWIN) {
		drawin_t *d = globalconf.mouse_under.ptr.drawin;
		luaA_object_push(L, d);
		if (lua_isnil(L, -1)) {
			warn("mouse::leave on unregistered drawin %p", (void*)d);
		}
		luaA_object_emit_signal(L, -1, "mouse::leave", 0);
		lua_pop(L, 1);
	}
	globalconf.mouse_under.type = UNDER_NONE;

	/* Also clear drawable tracking - emit leave on drawable if any */
	if (globalconf.drawable_under_mouse != NULL) {
		luaA_object_push(L, globalconf.drawable_under_mouse);
		luaA_object_emit_signal(L, -1, "mouse::leave", 0);
		lua_pop(L, 1);
		luaA_object_unref(L, globalconf.drawable_under_mouse);
		globalconf.drawable_under_mouse = NULL;
	}
}

/* Helper function to emit mouse::enter on a client */
static void
mouse_emit_client_enter(lua_State *L, client_t *c)
{
	luaA_object_push(L, c);
	luaA_object_emit_signal(L, -1, "mouse::enter", 0);
	lua_pop(L, 1);
	globalconf.mouse_under.type = UNDER_CLIENT;
	globalconf.mouse_under.ptr.client = c;
}

/* Helper function to emit mouse::enter on a drawin */
static void
mouse_emit_drawin_enter(lua_State *L, drawin_t *d)
{
	luaA_object_push(L, d);
	if (lua_isnil(L, -1)) {
		warn("mouse::enter on unregistered drawin %p", (void*)d);
	}
	luaA_object_emit_signal(L, -1, "mouse::enter", 0);
	lua_pop(L, 1);
	globalconf.mouse_under.type = UNDER_DRAWIN;
	globalconf.mouse_under.ptr.drawin = d;
}

static bool
is_client_valid(Client* client)
{
	if (client == NULL)
		return false;

	foreach(elem, globalconf.clients)
		if (*elem == client)
			return true;

	return false;
}

/** Is \a ptr a drawin this compositor currently tracks? */
static bool
is_drawin_valid(void *ptr)
{
	if (ptr == NULL)
		return false;

	foreach(elem, globalconf.drawins)
		if (*elem == ptr)
			return true;

	return false;
}

/** Is \a ptr a layer surface this compositor currently tracks? */
static bool
is_layersurface_valid(void *ptr)
{
	Monitor *m;
	LayerSurface *l;
	int i;

	if (ptr == NULL)
		return false;

	wl_list_for_each(m, &mons, link)
		for (i = 0; i < 4; i++)
			wl_list_for_each(l, &m->layers[i], link)
				if (l == ptr)
					return true;

	return false;
}

void
motionnotify(uint32_t time, struct wlr_input_device *device, double dx, double dy,
		double dx_unaccel, double dy_unaccel)
{
	double sx = 0, sy = 0, sx_confined, sy_confined;
	Client *c = NULL, *w = NULL;
	LayerSurface *l = NULL;
	struct wlr_surface *surface = NULL;

	/* Find the client under the pointer and send the event along. */
	xytonode(cursor->x, cursor->y, &surface, &c, NULL, NULL, NULL, &sx, &sy);

	if (seat->pointer_state.button_count > 0 && !seat->drag
			&& surface != seat->pointer_state.focused_surface
			&& toplevel_from_wlr_surface(seat->pointer_state.focused_surface, &w, &l) >= 0) {
		c = w;
		surface = seat->pointer_state.focused_surface;
		sx = cursor->x - (l ? l->scene->node.x : w->geometry.x);
		sy = cursor->y - (l ? l->scene->node.y : w->geometry.y);
	}

	/* time is 0 in internal calls meant to restore pointer focus. */
	if (time) {
		wlr_relative_pointer_manager_v1_send_relative_motion(
				relative_pointer_mgr, seat, (uint64_t)time * 1000,
				dx, dy, dx_unaccel, dy_unaccel);

		/* Note: Constraint selection is done in focusclient(), not here.
		 * dwl/somewm previously iterated all constraints here which caused
		 * the "last constraint wins" bug breaking games like Minecraft. */

		if (active_constraint) {
			toplevel_from_wlr_surface(active_constraint->surface, &c, &l);
			if ((c || l) && active_constraint->surface == seat->pointer_state.focused_surface) {
				/* Layer surfaces can hold constraints too, e.g., the
				 * capture surface of lan-mouse at the screen edge. */
				if (l) {
					sx = cursor->x - l->scene->node.x;
					sy = cursor->y - l->scene->node.y;
				} else {
					sx = cursor->x - c->geometry.x - c->bw;
					sy = cursor->y - c->geometry.y - c->bw;
				}
				if (wlr_region_confine(&active_constraint->region, sx, sy,
						sx + dx, sy + dy, &sx_confined, &sy_confined)) {
					dx = sx_confined - sx;
					dy = sy_confined - sy;
				}

				if (active_constraint->type == WLR_POINTER_CONSTRAINT_V1_LOCKED)
					return;
			}
		}

		wlr_cursor_move(cursor, device, dx, dy);
		wlr_idle_notifier_v1_notify_activity(idle_notifier, seat);
		some_notify_activity();

		/* Update selected monitor when cursor crosses monitor boundaries.
		 * Without this, layer-shell clients (rofi, etc.) that don't specify
		 * an output get assigned to the stale selmon in createlayersurface(). */
		{
			Monitor *mon = xytomon(cursor->x, cursor->y);
			if (mon && mon != selmon)
				selmon = mon;
		}
	}

	/* Update drag icon's position */
	wlr_scene_node_set_position(&drag_icon->node, (int)round(cursor->x), (int)round(cursor->y));


	/* If drag source became invalid, clear it. */
	if (seat->drag && !is_client_valid(drag_source_client))
		drag_source_client = NULL;

	/* During active drag over compositor surfaces (wibars), don't clear
	 * drag focus — that would cancel the drag on drop. Instead, keep
	 * sending motion events with coordinates projected onto the focused
	 * surface so the source app knows the pointer is outside its window
	 * (e.g., Firefox uses out-of-bounds coords to trigger tab detach). */
	if (seat->drag && drag_source_client && !surface) {
		struct wlr_surface *source_surface = client_surface(drag_source_client);
		if (source_surface) {
			double fx, fy;
			cursor_to_client_coordinates(drag_source_client, &fx, &fy);
			if (seat->pointer_state.focused_surface != source_surface)
				wlr_seat_pointer_notify_enter(seat, source_surface, fx, fy);
			wlr_seat_pointer_notify_motion(seat, time, fx, fy);
		}
		return;
	}

	/* If mousegrabber is active, route event to Lua callback (AwesomeWM behavior:
	 * check mousegrabber BEFORE enter/leave signals to filter them during grabs) */
	if (event_handle_mousegrabber(cursor->x, cursor->y, 0))
		return; /* Don't process event further (skip enter/leave signals, pointerfocus) */

	/* Track which object is under the cursor and emit enter/leave/move signals
	 * (only when mousegrabber is NOT active - filtered above) */
	if (time && !globalconf.mouse_under.ignore_next_enter_leave) {
		lua_State *L = globalconf_get_lua_State();
		Client *current_client = NULL;
		drawin_t *current_drawin = NULL;
		drawable_t *titlebar_drawable = NULL;

		/* Find what's under cursor */
		xytonode(cursor->x, cursor->y, NULL, &current_client, NULL, &current_drawin, &titlebar_drawable, NULL, NULL);

		if (current_client) {
			/* Mouse is over a client */
			if (globalconf.mouse_under.type != UNDER_CLIENT ||
			    globalconf.mouse_under.ptr.client != current_client) {
				/* Different object - emit leave on old, enter on new */
				mouse_emit_leave(L);
				mouse_emit_client_enter(L, current_client);
			}

			/* Always emit mouse::move on current client */
			luaA_object_push(L, current_client);
			if (lua_isnil(L, -1)) {
				warn("mouse::move on unregistered client %p", (void*)current_client);
			}
			lua_pushinteger(L, (int)(cursor->x - current_client->geometry.x));
			lua_pushinteger(L, (int)(cursor->y - current_client->geometry.y));
			luaA_object_emit_signal(L, -3, "mouse::move", 2);
			lua_pop(L, 1);

			/* Check if mouse is over a titlebar drawable - emit signals for widget hover */
			if (titlebar_drawable) {
				luaA_object_push(L, current_client);
				luaA_object_push_item(L, -1, titlebar_drawable);
				if (lua_isnil(L, -1)) {
					lua_pop(L, 2);
				} else {
				event_drawable_under_mouse(L, -1);

				/* Emit mouse::move on titlebar drawable with local coordinates */
				int tb_x = (int)(cursor->x - current_client->geometry.x);
				int tb_y = (int)(cursor->y - current_client->geometry.y);
				client_get_drawable_offset(current_client, &tb_x, &tb_y);
				lua_pushinteger(L, tb_x);
				lua_pushinteger(L, tb_y);
				luaA_object_emit_signal(L, -3, "mouse::move", 2);

				lua_pop(L, 2);  /* pop drawable and client */
				}
			} else if (globalconf.drawable_under_mouse) {
				/* Left titlebar area - emit leave on previous drawable */
				lua_pushnil(L);
				event_drawable_under_mouse(L, -1);
				lua_pop(L, 1);
			}

		} else if (current_drawin) {
			/* Mouse over drawin - emit signals on drawable for widget hover */
			if (globalconf.mouse_under.type != UNDER_DRAWIN ||
			    globalconf.mouse_under.ptr.drawin != current_drawin) {
				mouse_emit_leave(L);
				mouse_emit_drawin_enter(L, current_drawin);
			}

			luaA_object_push(L, current_drawin);
			if (lua_isnil(L, -1)) {
				warn("mouse event on unregistered drawin %p", (void*)current_drawin);
				lua_pop(L, 1);
			} else {
				luaA_object_push_item(L, -1, current_drawin->drawable);
				event_drawable_under_mouse(L, -1);

				lua_pushinteger(L, (int)cursor->x - current_drawin->x);
				lua_pushinteger(L, (int)cursor->y - current_drawin->y);
				luaA_object_emit_signal(L, -3, "mouse::move", 2);

				lua_pop(L, 2);
			}

		} else {
			/* Mouse is over empty space - emit leave if we were over something */
			if (globalconf.mouse_under.type != UNDER_NONE) {
				mouse_emit_leave(L);
			}
		}
	}

	/* Reset the ignore flag after processing */
	if (globalconf.mouse_under.ignore_next_enter_leave) {
		globalconf.mouse_under.ignore_next_enter_leave = false;
	}

	/* If there's no client surface under the cursor, set the cursor image.
	 * Check if pointer is over a drawin with a custom cursor first. */
	if (!surface && !seat->drag) {
		drawin_t *hover_drawin = NULL;
		xytonode(cursor->x, cursor->y, NULL, NULL, NULL, &hover_drawin, NULL, NULL, NULL);
		if (hover_drawin && hover_drawin->cursor)
			wlr_cursor_set_xcursor(cursor, cursor_mgr, hover_drawin->cursor);
		else
			wlr_cursor_set_xcursor(cursor, cursor_mgr, selected_root_cursor ? selected_root_cursor : "default");
	}

	/* Tablet-capable clients should receive stylus motion via tablet-v2 only.
	 * Suppress wl_pointer motion emulation to avoid duplicate events in apps
	 * like Krita's tablet tester. */
	if (time && !seat->drag && device && device->type == WLR_INPUT_DEVICE_TABLET) {
		TrackedTablet *tt = find_tracked_tablet_by_device(device);
		struct wlr_surface *tablet_surface = NULL;
		double tablet_sx = 0.0, tablet_sy = 0.0;

		xytonode(cursor->x, cursor->y, &tablet_surface, NULL, NULL, NULL, NULL,
				&tablet_sx, &tablet_sy);

		if (tt && tt->tablet_v2 && tablet_surface
				&& wlr_surface_accepts_tablet_v2(tablet_surface, tt->tablet_v2)) {
			wlr_seat_pointer_notify_clear_focus(seat);
			return;
		}
	}

	pointerfocus(c, surface, sx, sy, time);
}

void
motionrelative(struct wl_listener *listener, void *data)
{
	/* This event is forwarded by the cursor when a pointer emits a _relative_
	 * pointer motion event (i.e. a delta) */
	struct wlr_pointer_motion_event *event = data;
	/* The cursor doesn't move unless we tell it to. The cursor automatically
	 * handles constraining the motion to the output layout, as well as any
	 * special configuration applied for the specific input device which
	 * generated the event. You can pass NULL for the device if you want to move
	 * the cursor around without any input. */
	motionnotify(event->time_msec, &event->pointer->base, event->delta_x, event->delta_y,
			event->unaccel_dx, event->unaccel_dy);
}

/* moveresize() function removed - move/resize now handled by Lua mousegrabber
 * (awful.mouse.client.move/resize) via client button bindings in rc.lua */

void
outputmgrapply(struct wl_listener *listener, void *data)
{
	struct wlr_output_configuration_v1 *config = data;
	outputmgrapplyortest(config, 0);
}

void
outputmgrapplyortest(struct wlr_output_configuration_v1 *config, int test)
{
	/*
	 * Called when a client such as wlr-randr requests a change in output
	 * configuration. This is only one way that the layout can be changed,
	 * so any Monitor information should be updated by updatemons() after an
	 * output_layout.change event, not here.
	 */
	struct wlr_output_configuration_head_v1 *config_head;
	int ok = 1;

	wl_list_for_each(config_head, &config->heads, link) {
		struct wlr_output *wlr_output = config_head->state.output;
		Monitor *m = wlr_output->data;
		struct wlr_output_state state;

		/* Orphan output: createmon bailed (commit or render init failed).
		 * Skip; there is no Monitor to reconfigure. */
		if (!m)
			continue;

		/* Ensure displays previously disabled by wlr-output-power-management-v1
		 * are properly handled*/
		m->asleep = 0;

		wlr_output_state_init(&state);
		wlr_output_state_set_enabled(&state, config_head->state.enabled);
		if (!config_head->state.enabled)
			goto apply_or_test;

		if (config_head->state.mode)
			wlr_output_state_set_mode(&state, config_head->state.mode);
		else
			wlr_output_state_set_custom_mode(&state,
					config_head->state.custom_mode.width,
					config_head->state.custom_mode.height,
					config_head->state.custom_mode.refresh);

		wlr_output_state_set_transform(&state, config_head->state.transform);
		wlr_output_state_set_scale(&state, config_head->state.scale);
		wlr_output_state_set_adaptive_sync_enabled(&state,
				config_head->state.adaptive_sync_enabled);

apply_or_test:
		ok &= test ? wlr_output_test_state(wlr_output, &state)
				: wlr_output_commit_state(wlr_output, &state);

		/* Don't move monitors if position wouldn't change. This avoids
		 * wlroots marking the output as manually configured.
		 * wlr_output_layout_add does not like disabled outputs */
		if (!test && wlr_output->enabled && (m->m.x != config_head->state.x || m->m.y != config_head->state.y))
			wlr_output_layout_add(output_layout, wlr_output,
					config_head->state.x, config_head->state.y);

		wlr_output_state_finish(&state);
	}

	if (ok)
		wlr_output_configuration_v1_send_succeeded(config);
	else
		wlr_output_configuration_v1_send_failed(config);
	wlr_output_configuration_v1_destroy(config);

	/* Force monitor refresh after output config change */
	updatemons(NULL, NULL);
}

void
outputmgrtest(struct wl_listener *listener, void *data)
{
	struct wlr_output_configuration_v1 *config = data;
	outputmgrapplyortest(config, 1);
}

void
pointerfocus(Client *c, struct wlr_surface *surface, double sx, double sy,
		uint32_t time)
{
	struct timespec now;

	/* A NULL surface means the cursor is over compositor-drawn chrome
	 * (titlebar/border), not the client. Clear pointer focus so the client gets
	 * wl_pointer.leave. Do NOT fall back to the client's main surface here: the
	 * cursor is above the content, so translating it yields an in-bounds top-row
	 * coordinate that leaks hover/clicks onto the client (issue: titlebar event
	 * propagation). */
	if (!surface) {
		wlr_seat_pointer_notify_clear_focus(seat);
		return;
	}

	/* Don't give pointer focus to clients when Lua-locked */
	if (some_is_lua_locked()) {
		wlr_seat_pointer_notify_clear_focus(seat);
		return;
	}

	/* Workaround for wlroots pointer enter race condition:
	 * wlr_seat_pointer_enter() caches focused_surface and returns early if
	 * it matches. But if the initial enter was called before the client bound
	 * wl_pointer (pointers list empty), the wl_pointer.enter event was never
	 * sent even though focused_surface was set. Clear the stale state so
	 * wlr_seat_pointer_enter() re-delivers the enter event. */
	if (seat->pointer_state.focused_surface == surface) {
		struct wlr_seat_client *sc = seat->pointer_state.focused_client;
		if (!sc || wl_list_empty(&sc->pointers)) {
			wlr_log(WLR_DEBUG, "[POINTER-REENTER] clearing stale pointer focus on %s "
				"(client had no wl_pointer resources)",
				c ? client_get_appid(c) : "?");
			wlr_seat_pointer_notify_clear_focus(seat);
		}
	}

	if (!time) {
		clock_gettime(CLOCK_MONOTONIC, &now);
		time = now.tv_sec * 1000 + now.tv_nsec / 1000000;
	}

	/* Deliver pointer enter + motion to the surface.
	 * wlr_seat_pointer_enter is a no-op if surface is already focused AND
	 * the client has pointer resources (normal case). */
	wlr_seat_pointer_notify_enter(seat, surface, sx, sy);
	wlr_seat_pointer_notify_motion(seat, time, sx, sy);
}

void
printstatus(void)
{
	/* Status output removed - use Lua signals (client.connect_signal) instead */
}

#define SESSION_ENV_EXPORT_TIMEOUT_MS 5000

/* Hand WAYLAND_DISPLAY, DISPLAY and XDG_CURRENT_DESKTOP to the systemd user
 * manager and the D-Bus activation environment, so the services they start
 * (xdg-desktop-portal and its wlr backend above all) can find this session.
 * Without it the portal has no display to capture and somewm.portal's UseIn
 * never matches. Only a session on real hardware owns those variables; a
 * nested or headless instance would overwrite the host's.
 * Returns the child PID, or -1 if no export was spawned. */
static pid_t
export_session_environment(void)
{
	static const char *const names[] = {
		"WAYLAND_DISPLAY", "DISPLAY", "XDG_CURRENT_DESKTOP"
	};
	const char *argv[LENGTH(names) + 3];
	int argc = 0;

	if (!session)
		return -1;

	argv[argc++] = "dbus-update-activation-environment";
	argv[argc++] = "--systemd";
	for (size_t i = 0; i < LENGTH(names); i++)
		if (getenv(names[i]))
			argv[argc++] = names[i];
	argv[argc] = NULL;

	pid_t pid = fork();
	if (pid < 0) {
		fprintf(stderr, "somewm: failed to fork environment export: %s\n",
		        strerror(errno));
		return -1;
	}
	if (pid != 0)
		return pid;
	execvp(argv[0], (char *const *)argv);
	_exit(127);
}

/* Wait (bounded) for the early environment export child so systemd units
 * ordered After=somewm.service see WAYLAND_DISPLAY and DISPLAY once READY=1
 * is sent. Never blocks indefinitely if D-Bus is missing or hung. */
static void
wait_for_session_environment(void)
{
	if (env_export_pid <= 0)
		return;

	int ret = sd_notify_wait_child(env_export_pid, sigchld_pipe[0],
	                               sigchld_pipe[1],
	                               SESSION_ENV_EXPORT_TIMEOUT_MS);
	if (ret == 0) {
		fprintf(stderr,
		        "somewm: timed out waiting for session environment export\n");
	} else if (ret < 0) {
		fprintf(stderr,
		        "somewm: failed waiting for session environment export: %s\n",
		        strerror(errno));
	}
	env_export_pid = -1;
}

/* Notify systemd readiness unconditionally whenever NOTIFY_SOCKET was set,
 * so Type=notify never times out regardless of session/backend type. */
static void
notify_systemd_ready(void)
{
	if (!notify_socket_path[0])
		return;

	if (!sd_notify_send(notify_socket_path, "READY=1")) {
		fprintf(stderr, "somewm: failed to notify readiness on %s: %s\n",
		        notify_socket_path, strerror(errno));
	}
	notify_socket_path[0] = '\0';
}

void
powermgrsetmode(struct wl_listener *listener, void *data)
{
	struct wlr_output_power_v1_set_mode_event *event = data;
	struct wlr_output_state state;
	Monitor *m = event->output->data;

	if (!m)
		return;

	wlr_output_state_init(&state);
	m->gamma_lut_changed = 1; /* Reapply gamma LUT when re-enabling the ouput */
	wlr_output_state_set_enabled(&state, event->mode);
	wlr_output_commit_state(m->wlr_output, &state);
	wlr_output_state_finish(&state);

	m->asleep = !event->mode;
	wlr_log(WLR_ERROR, "[HOTPLUG] powermgrsetmode: %s mode=%d asleep=%d",
		m->wlr_output->name, event->mode, m->asleep);
	updatemons(NULL, NULL);
}

void
rendermon(struct wl_listener *listener, void *data)
{
	/* This function is called every time an output is ready to display a frame,
	 * generally at the output's refresh rate (e.g. 60Hz). */
	Monitor *m = wl_container_of(listener, m, frame);
	Client *c;
	struct timespec now;
	bool presented = false;

	/* Safety: scene_output may not exist yet if frame fires before createmon
	 * finishes (possible on NVIDIA), or output may be disabled */
	if (!m->scene_output)
		return;
	if (!m->wlr_output->enabled)
		goto skip;

	/* Render if no XDG clients have an outstanding resize and are visible on
	 * this monitor. */
	foreach(client, globalconf.clients) {
		c = *client;
		if (c->resize && !some_client_get_floating(c) && c->mon == m && !client_is_stopped(c))
			goto skip;
	}

	/* needs_frame is true only when there is something to present;
	 * wlr_scene_output_commit() returns true without presenting otherwise, so
	 * sample it first to count only real presents. */
	presented = wlr_scene_output_needs_frame(m->scene_output);
	if (!wlr_scene_output_commit(m->scene_output, NULL))
		wlr_log(WLR_DEBUG, "[HOTPLUG] rendermon commit failed: %s",
			m->wlr_output->name);
	else if (presented)
		globalconf.frame_commit_count++;

skip:
	clock_gettime(CLOCK_MONOTONIC, &now);
	wlr_scene_output_send_frame_done(m->scene_output, &now);
}

void
requestdecorationmode(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, set_decoration_mode);
	if (c->surface.xdg->initialized)
		wlr_xdg_toplevel_decoration_v1_set_mode(c->decoration,
				WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
}

void
requeststartdrag(struct wl_listener *listener, void *data)
{
	struct wlr_seat_request_start_drag_event *event = data;

	if (wlr_seat_validate_pointer_grab_serial(seat, event->origin,
			event->serial)) {
		wlr_seat_start_pointer_drag(seat, event->drag, event->serial);

		/* Remember source client where drag started.  */
		Client *c = NULL;
		LayerSurface *l = NULL;
		toplevel_from_wlr_surface(event->origin, &c, &l);

		drag_source_client = c;
	}
	else {
		drag_source_client = NULL;
		wlr_data_source_destroy(event->drag->source);
	}
}

void
requestmonstate(struct wl_listener *listener, void *data)
{
	struct wlr_output_event_request_state *event = data;
	uint32_t committed = event->state->committed;

	wlr_log(WLR_ERROR, "[HOTPLUG] requestmonstate: %s", event->output->name);
	if (!wlr_output_commit_state(event->output, event->state)) {
		wlr_log(WLR_ERROR, "[HOTPLUG] requestmonstate commit FAILED: %s",
			event->output->name);
		updatemons(NULL, NULL);
		return;
	}

	/* Emit property::* signals on the output object so Lua stays in sync
	 * when external tools (wlr-randr, kanshi) change output state. */
	if (globalconf_L) {
		Monitor *m = event->output->data;
		if (m && m->output) {
			luaA_object_push(globalconf_L, m->output);
			if (committed & WLR_OUTPUT_STATE_ENABLED)
				luaA_object_emit_signal(globalconf_L, -1, "property::enabled", 0);
			if (committed & WLR_OUTPUT_STATE_SCALE) {
				luaA_object_emit_signal(globalconf_L, -1, "property::scale", 0);
				/* Also emit on screen for backward compat */
				screen_t *screen = luaA_screen_get_by_monitor(globalconf_L, m);
				if (screen) {
					luaA_object_push(globalconf_L, screen);
					luaA_object_emit_signal(globalconf_L, -1, "property::scale", 0);
					lua_pop(globalconf_L, 1);
				}
			}
			if (committed & WLR_OUTPUT_STATE_TRANSFORM)
				luaA_object_emit_signal(globalconf_L, -1, "property::transform", 0);
			if (committed & WLR_OUTPUT_STATE_MODE)
				luaA_object_emit_signal(globalconf_L, -1, "property::mode", 0);
			if (committed & WLR_OUTPUT_STATE_ADAPTIVE_SYNC_ENABLED)
				luaA_object_emit_signal(globalconf_L, -1, "property::adaptive_sync", 0);
			lua_pop(globalconf_L, 1);
		}
	}

	updatemons(NULL, NULL);
}

/* Query whether the client's current layout intentionally positions
 * tiled clients outside the monitor's bounds and therefore relies on
 * the surface being clipped to the monitor to keep offscreen tiles
 * from leaking onto adjacent physical monitors. Currently only the
 * carousel layout has this semantic; most layouts keep clients within
 * their workarea, and floating/user-driven positioning must render
 * across monitor boundaries (e.g. during a cross-monitor drag). */
static bool
client_layout_clips_offscreen(Client *c)
{
	lua_State *L = globalconf_get_lua_State();
	bool result = false;

	if (!L)
		return false;

	luaA_object_push(L, c);
	if (!lua_isuserdata(L, -1)) {
		lua_pop(L, 1);
		return false;
	}
	lua_getfield(L, -1, "first_tag");
	if (lua_isuserdata(L, -1)) {
		lua_getfield(L, -1, "layout");
		if (lua_istable(L, -1)) {
			lua_getfield(L, -1, "name");
			if (lua_isstring(L, -1)) {
				const char *name = lua_tostring(L, -1);
				result = strcmp(name, "carousel") == 0
					|| strcmp(name, "carousel.vertical") == 0;
			}
			lua_pop(L, 1);
		}
		lua_pop(L, 1);
	}
	lua_pop(L, 2);

	return result;
}

/* Apply geometry to wlroots scene graph - Wayland-specific rendering layer.
 * This function ONLY updates wlroots; it does NOT modify c->geometry or emit signals.
 * Called by resize() for interactive resize and client_resize_do() for Lua-initiated resize.
 */
void
apply_geometry_to_wlroots(Client *c)
{
	struct wlr_box clip;
	int titlebar_left, titlebar_top;
	int frame_w, frame_h;

	if (!c->scene || !client_surface(c) || !client_surface(c)->mapped)
		return;

	/* Get titlebar sizes - they occupy space inside geometry.
	 * When fullscreen, ignore titlebar sizes - surface should cover entire geometry. */
	titlebar_left = c->fullscreen ? 0 : c->titlebar[CLIENT_TITLEBAR_LEFT].size;
	titlebar_top = c->fullscreen ? 0 : c->titlebar[CLIENT_TITLEBAR_TOP].size;

	/* The frame footprint is the geometry plus the border drawn outside it */
	frame_w = c->geometry.width + 2 * c->bw;
	frame_h = c->geometry.height + 2 * c->bw;

	/* Update scene-graph position and borders */
	wlr_scene_node_set_position(&c->scene->node, c->geometry.x, c->geometry.y);
	/* Offset scene_surface by titlebar sizes (titlebars occupy space in geometry) */
	wlr_scene_node_set_position(&c->scene_surface->node, c->bw + titlebar_left, c->bw + titlebar_top);
	/* popups tracks scene_surface's offset exactly, so popups stay correctly
	 * positioned, but (unlike scene_surface) is never clipped. Also keep it
	 * raised above borders/shadow: siblings created later in c->scene (the
	 * border loop in mapnotify, the lazily-created shadow below) stack on
	 * top by default, which would otherwise paint over open popups. */
	wlr_scene_node_set_position(&c->popups->node, c->bw + titlebar_left, c->bw + titlebar_top);
	wlr_scene_node_raise_to_top(&c->popups->node);
	wlr_scene_rect_set_size(c->border[0], frame_w, c->bw);
	wlr_scene_rect_set_size(c->border[1], frame_w, c->bw);
	wlr_scene_rect_set_size(c->border[2], c->bw, c->geometry.height);
	wlr_scene_rect_set_size(c->border[3], c->bw, c->geometry.height);
	wlr_scene_node_set_position(&c->border[1]->node, 0, frame_h - c->bw);
	wlr_scene_node_set_position(&c->border[2]->node, 0, c->bw);
	wlr_scene_node_set_position(&c->border[3]->node, frame_w - c->bw, c->bw);

	/* Update shadow geometry (lazy creation if needed) */
	{
		const shadow_config_t *shadow_config = shadow_get_effective_config(
			c->shadow_config, false);
		if (shadow_config && shadow_config->enabled) {
			if (c->shadow.tree) {
				shadow_update_geometry(&c->shadow, shadow_config,
					frame_w, frame_h);
			} else {
				shadow_create(c->scene, &c->shadow, shadow_config,
					frame_w, frame_h);
			}
		}
	}

	/* Update titlebar positions - they depend on current geometry */
	client_update_titlebar_positions(c);

	/* Request size change from client (subtract borders AND titlebars from geometry)
	 * CRITICAL: Only send configure if there's no pending resize waiting for client commit.
	 * Without this check, we flood the client with configure events on every refresh cycle,
	 * which crashes Firefox and other clients that can't handle rapid configure floods. */
	if (!c->resize) {
		/* Sync xdg-shell fullscreen state with c->fullscreen so the client
		 * knows it is fullscreen. Done here (not in client_set_fullscreen)
		 * so it batches into the same configure as the size change. */
		if (c->client_type == XDGShell && c->surface.xdg && c->surface.xdg->toplevel
				&& c->surface.xdg->toplevel->scheduled.fullscreen != c->fullscreen)
			client_set_fullscreen_internal(c, c->fullscreen);
#ifdef XWAYLAND
		else if (c->client_type == X11 && c->surface.xwayland
				&& c->surface.xwayland->fullscreen != c->fullscreen)
			client_set_fullscreen_internal(c, c->fullscreen);
#endif
		if (c->fullscreen) {
			/* Fullscreen: no titlebars (and bw is 0), client gets the full geometry */
			c->resize = client_set_size(c, c->geometry.width, c->geometry.height);
		} else {
			int sw = c->geometry.width
				- titlebar_left - c->titlebar[CLIENT_TITLEBAR_RIGHT].size;
			int sh = c->geometry.height
				- titlebar_top - c->titlebar[CLIENT_TITLEBAR_BOTTOM].size;
			if (sw < 1) sw = 1;
			if (sh < 1) sh = 1;
			c->resize = client_set_size(c, sw, sh);
		}
	}
	client_get_clip(c, &clip);

	/* Clip the surface to its assigned monitor only for layouts that
	 * intentionally position tiled clients offscreen (carousel). For
	 * floating or unmanaged clients (user-authoritative geometry) and
	 * for layouts that keep clients within their workarea, skip the
	 * clamp so the scene graph can render the surface on whichever
	 * outputs it overlaps, e.g. during a cross-monitor drag where
	 * c->mon stays on the source monitor until the pointer crosses. */
	bool clamp_to_mon = c->mon
		&& !client_is_unmanaged(c)
		&& !some_client_get_floating(c)
		&& client_layout_clips_offscreen(c);

	/* Clip client content to its assigned monitor bounds so offscreen
	 * clients (e.g. carousel scrolling layout) don't render on adjacent
	 * monitors. For fully-inside clients this is just a bounds check.
	 *
	 * We toggle individual child scene nodes (surface, borders, shadow,
	 * titlebars) rather than c->scene->node which the banning system
	 * controls. */
	if (clamp_to_mon) {
		struct wlr_box mon = c->mon->m;
		bool fully_inside =
			c->geometry.x >= mon.x &&
			c->geometry.y >= mon.y &&
			c->geometry.x + c->geometry.width <= mon.x + mon.width &&
			c->geometry.y + c->geometry.height <= mon.y + mon.height;

		if (fully_inside) {
			/* Common case: everything visible, no clipping needed.
			 * Re-enable surface/borders/shadow that may have been hidden.
			 * Titlebars are managed by client_update_titlebar_positions(). */
			wlr_scene_node_set_enabled(&c->scene_surface->node, true);
			for (int i = 0; i < 4; i++)
				wlr_scene_node_set_enabled(&c->border[i]->node, true);
			if (c->shadow.tree)
				wlr_scene_node_set_enabled(&c->shadow.tree->node, true);
		} else {
			/* Client extends past monitor. Clip the surface to the
			 * visible rectangle; decorations only hide when fully
			 * offscreen (carousel scrolling) because wlr_scene_rect/
			 * buffer have no clip API. */
			int cx = c->geometry.x + c->bw + titlebar_left;
			int cy = c->geometry.y + c->bw + titlebar_top;
			int vl = cx > mon.x ? cx : mon.x;
			int vt = cy > mon.y ? cy : mon.y;
			int vr = (cx + clip.width) < (mon.x + mon.width)
				? (cx + clip.width) : (mon.x + mon.width);
			int vb = (cy + clip.height) < (mon.y + mon.height)
				? (cy + clip.height) : (mon.y + mon.height);

			bool partially_visible = vr > vl && vb > vt;

			if (partially_visible) {
				clip.x += vl - cx;
				clip.y += vt - cy;
				clip.width = vr - vl;
				clip.height = vb - vt;
			}

			wlr_scene_node_set_enabled(&c->scene_surface->node, partially_visible);
			for (int i = 0; i < 4; i++)
				wlr_scene_node_set_enabled(&c->border[i]->node, partially_visible);
			if (c->shadow.tree)
				wlr_scene_node_set_enabled(&c->shadow.tree->node, partially_visible);

			/* Titlebar buffers: client_update_titlebar_positions()
			 * already enables them based on size/fullscreen. Only
			 * forcibly disable when fully offscreen. */
			if (!partially_visible) {
				for (client_titlebar_t bar = CLIENT_TITLEBAR_TOP;
						bar < CLIENT_TITLEBAR_COUNT; bar++) {
					if (c->titlebar[bar].scene_buffer)
						wlr_scene_node_set_enabled(
							&c->titlebar[bar].scene_buffer->node, false);
				}
			}
		}
	} else {
		/* Not under a clip-offscreen layout: let the scene graph render
		 * the surface on whichever outputs its geometry intersects.
		 * Mirror the fully_inside branch so a transition out of a
		 * clip-offscreen layout recovers nodes that were previously
		 * disabled. Titlebars stay idempotently managed by
		 * client_update_titlebar_positions() above. */
		wlr_scene_node_set_enabled(&c->scene_surface->node, true);
		for (int i = 0; i < 4; i++)
			wlr_scene_node_set_enabled(&c->border[i]->node, true);
		if (c->shadow.tree)
			wlr_scene_node_set_enabled(&c->shadow.tree->node, true);
	}

	wlr_scene_subsurface_tree_set_clip(&c->scene_surface->node, &clip);
}

void
resize(Client *c, struct wlr_box geo, int interact)
{
	struct wlr_box *bbox;

	if (!c->mon || !client_surface(c)->mapped)
		return;

	bbox = interact ? &sgeom : &c->mon->w;

	client_set_bounds(c, geo.width, geo.height);
	c->geometry = geo;
	applybounds(c, bbox);

	/* Apply aspect ratio constraint (Wayland equivalent of ICCCM aspect hints).
	 * Works on full geometry (including titlebars) to match
	 * the ratio captured from Lua (geo.width / geo.height). */
	if (c->aspect_ratio > 0 && !c->fullscreen && !c->maximized) {
		int w = c->geometry.width;
		int h = c->geometry.height;
		if (w > 0 && h > 0) {
			double current = (double)w / h;
			/* Tolerance: ~1 pixel to prevent rounding oscillation */
			double epsilon = 1.5 / (double)h;
			if (current - c->aspect_ratio > epsilon) {
				c->geometry.width = (int)(h * c->aspect_ratio + 0.5);
			} else if (c->aspect_ratio - current > epsilon) {
				c->geometry.height = (int)(w / c->aspect_ratio + 0.5);
			}
		}
	}

	/* Apply to wlroots rendering */
	apply_geometry_to_wlroots(c);

	/* Emit signal for geometry change listeners */
	luaA_emit_signal_global("client::property::geometry");
}

/* ============================================================================
 * GLIB MAIN LOOP INTEGRATION - Matches AwesomeWM Architecture
 * ============================================================================
 * This section implements GLib as the primary event loop with Wayland
 * integration via GSource, exactly matching AwesomeWM's pattern of using
 * a custom poll function to handle refresh cycles before polling.
 */

/* GSource for Wayland event loop integration */
typedef struct {
	GSource source;
	GPollFD poll_fd;
	struct wl_event_loop *loop;
} WaylandSource;

/* Time tracking for performance monitoring (matches AwesomeWM) */
static struct timeval last_wakeup;
static float main_loop_iteration_limit = 0.1f;

/* Recursion guard for some_refresh() */
static bool in_refresh = false;

#ifdef SOMEWM_BENCH
#include <stdint.h>

#define BENCH_FRAME_HISTORY 1000

static uint64_t bench_frame_times_ns[BENCH_FRAME_HISTORY];
static int bench_frame_index = 0;
static int bench_frame_count = 0;
static uint64_t bench_refresh_count = 0;

static uint64_t
timespec_diff_ns(struct timespec *start, struct timespec *end)
{
    return (uint64_t)(end->tv_sec - start->tv_sec) * 1000000000ULL
         + (uint64_t)(end->tv_nsec - start->tv_nsec);
}

void
bench_frame_stats_get(uint64_t *count, uint64_t *min_ns, uint64_t *max_ns,
                      uint64_t *avg_ns, uint64_t *p99_ns)
{
    *count = bench_refresh_count;
    if (bench_frame_count == 0) {
        *min_ns = *max_ns = *avg_ns = *p99_ns = 0;
        return;
    }

    /* Copy and sort for percentile calculation */
    int n = bench_frame_count < BENCH_FRAME_HISTORY
          ? bench_frame_count : BENCH_FRAME_HISTORY;
    uint64_t sorted[BENCH_FRAME_HISTORY];
    memcpy(sorted, bench_frame_times_ns, n * sizeof(uint64_t));

    /* Simple insertion sort - n is at most 1000 */
    for (int i = 1; i < n; i++) {
        uint64_t key = sorted[i];
        int j = i - 1;
        while (j >= 0 && sorted[j] > key) {
            sorted[j + 1] = sorted[j];
            j--;
        }
        sorted[j + 1] = key;
    }

    *min_ns = sorted[0];
    *max_ns = sorted[n - 1];

    uint64_t sum = 0;
    for (int i = 0; i < n; i++)
        sum += sorted[i];
    *avg_ns = sum / n;

    int p99_idx = (int)((n - 1) * 0.99);
    *p99_ns = sorted[p99_idx];
}

void
bench_frame_stats_reset(void)
{
    bench_frame_index = 0;
    bench_frame_count = 0;
    bench_refresh_count = 0;
}
#endif

/* Forward declaration */
void some_refresh(void);

/* WaylandSource prepare callback - called before polling */
static gboolean
wayland_source_prepare(GSource *source, gint *timeout)
{
	/* Don't force immediate dispatch, let GLib handle timeout.
	 * The custom poll function will handle refresh timing. */
	*timeout = -1;
	return FALSE;
}

/* WaylandSource check callback - check if fd has events */
static gboolean
wayland_source_check(GSource *source)
{
	WaylandSource *wl_source = (WaylandSource *)source;

	/* Check if our fd has events ready */
	return wl_source->poll_fd.revents & G_IO_IN;
}

/* WaylandSource dispatch callback - process Wayland events */
static gboolean
wayland_source_dispatch(GSource *source, GSourceFunc callback, gpointer user_data)
{
	WaylandSource *wl_source = (WaylandSource *)source;

	/* Dispatch all pending Wayland events (non-blocking)
	 * This processes backend events, client requests, etc. */
	wl_event_loop_dispatch(wl_source->loop, 0);

	return G_SOURCE_CONTINUE;
}

/* WaylandSource function table */
static GSourceFuncs wayland_source_funcs = {
	wayland_source_prepare,
	wayland_source_check,
	wayland_source_dispatch,
	NULL,  /* finalize */
	NULL,  /* closure_callback */
	NULL   /* closure_marshal */
};

/* Create GSource for Wayland event loop */
static GSource *
create_wayland_source(struct wl_event_loop *loop)
{
	WaylandSource *wl_source;
	GSource *source;
	int fd;

	/* Get the Wayland event loop's aggregate file descriptor */
	fd = wl_event_loop_get_fd(loop);
	if (fd < 0) {
		fprintf(stderr, "ERROR: Failed to get Wayland event loop fd\n");
		return NULL;
	}

	/* Create our custom GSource */
	source = g_source_new(&wayland_source_funcs, sizeof(WaylandSource));
	wl_source = (WaylandSource *)source;
	wl_source->loop = loop;

	/* Set up poll fd for GLib to monitor */
	wl_source->poll_fd.fd = fd;
	wl_source->poll_fd.events = G_IO_IN | G_IO_ERR | G_IO_HUP;
	g_source_add_poll(source, &wl_source->poll_fd);

	return source;
}

/* RefreshSource - runs the refresh cycle in GLib's prepare phase.
 *
 * some_refresh() executes Lua (the "refresh" signal, gears.timer delayed
 * calls, coroutines resumed from them), which can arm new GLib timeout
 * sources. GLib computes the poll timeout during the prepare phase, and a
 * same-thread g_source_attach() does not wake an already-computed poll, so
 * a timer armed any later in the iteration is invisible to it: on an idle
 * session the loop sleeps indefinitely while the timer is due, until an
 * unrelated fd event happens to wake it. Running the refresh here, at a
 * higher priority than the default-priority timeout sources, means sources
 * it arms are inserted into buckets this same prepare pass visits
 * afterwards, so they are included in this iteration's poll timeout. */
static gboolean
refresh_source_prepare(GSource *source, gint *timeout)
{
	lua_State *L = globalconf_get_lua_State();

	some_refresh();

	/* Check Lua stack integrity (matches AwesomeWM) */
	if (L && lua_gettop(L) != 0) {
		fprintf(stderr, "WARNING: Something left %d items on Lua stack, this is a bug!\n",
		        lua_gettop(L));
		luaA_dumpstack(L);
		lua_settop(L, 0);
	}

	/* Never ready: this source only does work in prepare */
	*timeout = -1;
	return FALSE;
}

static gboolean
refresh_source_check(GSource *source)
{
	return FALSE;
}

static gboolean
refresh_source_dispatch(GSource *source, GSourceFunc callback, gpointer user_data)
{
	return G_SOURCE_CONTINUE;
}

static GSourceFuncs refresh_source_funcs = {
	refresh_source_prepare,
	refresh_source_check,
	refresh_source_dispatch,
	NULL,  /* finalize */
	NULL,  /* closure_callback */
	NULL   /* closure_marshal */
};

/* Custom poll function - called by GLib before every poll() syscall.
 * The refresh cycle itself runs in refresh_source_prepare() so that timers
 * it arms count toward this iteration's poll timeout; what remains here is
 * the work that must happen after every prepare and right before sleeping.
 *
 * Matches AwesomeWM's awesome.c:a_glib_poll()
 */
static gint
some_glib_poll(GPollFD *ufds, guint nfsd, gint timeout)
{
	guint res;
	struct timeval now, length_time;
	float length;
	int saved_errno;

	/* Flush pending Wayland client data before polling
	 * Clients won't receive data until we flush */
	wl_display_flush_clients(dpy);

	/* Drain wlroots idle sources before sleeping. wlr_output_schedule_frame()
	 * (called by drawin_refresh_drawable() when a wibox redraws) queues the frame
	 * as a wl_event_loop idle, and idles only run inside wl_event_loop_dispatch().
	 * That otherwise happens solely when the loop fd is readable from input or
	 * client traffic (via wayland_source_dispatch), so a timer-driven redraw (e.g.
	 * textclock / awful.widget.watch) updates the scene buffer but is never
	 * committed on an idle session and the widget freezes until the next input.
	 * dispatch_idle runs exactly the queued idles (not fd sources, which stay with
	 * the GSource), presenting those frames every iteration. */
	wl_event_loop_dispatch_idle(some_get_event_loop());

	/* Check iteration performance (matches AwesomeWM) */
	gettimeofday(&now, NULL);
	timersub(&now, &last_wakeup, &length_time);
	length = (float)length_time.tv_sec + length_time.tv_usec * 1.0f / 1e6f;
	if (length > main_loop_iteration_limit) {
		fprintf(stderr, "WARNING: Last iteration took %.6f seconds (limit: %.6f)\n",
		        length, main_loop_iteration_limit);
		main_loop_iteration_limit = length;
	}

	/* Actually do the polling (matches AwesomeWM) */
	res = g_poll(ufds, nfsd, timeout);
	saved_errno = errno;
	gettimeofday(&last_wakeup, NULL);
	errno = saved_errno;

	return res;
}

/** Main refresh cycle (AwesomeWM pattern).
 *
 * This implements AwesomeWM's awesome_refresh() pattern for Wayland.
 * Called before every event loop iteration to apply all pending changes.
 *
 * Matches AwesomeWM's awesome.c a_glib_poll() which calls:
 *   awesome_refresh() -> client_refresh() -> client_geometry_refresh()
 *
 * Without this, geometry changes calculated in Lua never reach Wayland!
 */
void
some_refresh(void)
{
	/* Prevent recursive refresh calls (matches AwesomeWM pattern) */
	if (in_refresh)
		return;
	in_refresh = true;

#ifdef SOMEWM_BENCH
	struct timespec bench_start, bench_end;
	clock_gettime(CLOCK_MONOTONIC, &bench_start);
#endif

	/* Step 1: Emit refresh signal - triggers Lua layout calculations */
	luaA_emit_signal_global("refresh");

	/* Step 1.5: Tick frame-synced animations - tick callbacks that modify
	 * client geometry will have their changes applied by client_refresh()
	 * in the same cycle. */
	animation_tick_all();

	/* Step 2: Refresh drawins (wibox/panels) FIRST - matches AwesomeWM order
	 * AwesomeWM calls drawin_refresh() BEFORE client_refresh() in awesome_refresh().
	 * This ensures wibar geometry is applied before client layout calculations. */
	drawin_refresh();

	/* Step 3: Apply client changes (geometry, borders, focus)
	 * This matches AwesomeWM's client_refresh() which handles all client updates. */
	client_refresh();

	/* Step 4: Update client visibility (banning) */
	bool banning_pending = globalconf.need_lazy_banning;
	banning_refresh();

	/* Step 4.5: Re-evaluate pointer focus after visibility changes.
	 * When scene nodes are disabled (banned) wlroots sends wl_pointer.leave,
	 * but re-enabling them does not automatically send wl_pointer.enter.
	 * Without this, clients (notably Chromium) that were unbanned under a
	 * stationary cursor never regain pointer focus and stop receiving all
	 * input until the user moves the mouse. */
	if (banning_pending)
		motionnotify(0, NULL, 0, 0, 0, 0);

	/* Step 5: Update window stacking (Z-order)
	 * This matches AwesomeWM's awesome_refresh() which calls stack_refresh() */
	stack_refresh();

	/* Step 6: Destroy windows queued for deferred destruction (XWayland only)
	 * This matches AwesomeWM's deferred destruction pattern to avoid race conditions */
	client_destroy_later();

#ifdef SOMEWM_BENCH
	clock_gettime(CLOCK_MONOTONIC, &bench_end);
	uint64_t elapsed = timespec_diff_ns(&bench_start, &bench_end);
	bench_frame_times_ns[bench_frame_index] = elapsed;
	bench_frame_index = (bench_frame_index + 1) % BENCH_FRAME_HISTORY;
	bench_frame_count++;
	bench_refresh_count++;
#endif

	in_refresh = false;
}

void
run(char *startup_cmd)
{
	struct wl_event_loop *loop;
	GSource *wayland_source;

	/* Add a Unix socket to the Wayland display. */
	const char *socket = wl_display_add_socket_auto(dpy);
	if (!socket)
		die("startup: display_add_socket_auto");
	setenv("WAYLAND_DISPLAY", socket, 1);
	setenv("XDG_CURRENT_DESKTOP", "somewm", 0);
	env_export_pid = export_session_environment();

	/* Emit screen::scanning signal before backend starts creating monitors */
	if (globalconf_L) {
		screen_emit_scanning();
	}

	/* Start the backend. This will enumerate outputs and inputs, become the DRM
	 * master, etc. This will trigger createmon() for each detected output. */
	if (!wlr_backend_start(backend))
		die("startup: backend_start");

	/* Initialize tag objects after monitors are created */
	/* NOTE: Tags are now created entirely from Lua via awful.tag() in rc.lua (AwesomeWM-compatible)
	 * Removed C tag initialization to avoid creating duplicate tags without screen assignments */
	// luaA_tags_init(globalconf_L, TAGCOUNT, tag_names);

	/* Emit _added signals BEFORE rc.lua loads (AwesomeWM pattern).
	 * At this point, no handlers are connected, so these signals are effectively no-ops.
	 * This matches AwesomeWM's screen_scan() which emits _added before luaA_parserc().
	 * The ::connected mechanism in awful/screen.lua handles initial screens when
	 * rc.lua connects its handlers. */
	if (globalconf_L) {
		luaA_screen_emit_all_added(globalconf_L);
		/* The one and only baseline: everything C owns is attached either
		 * before this line, in setup(), or with an explicit exemption. Record
		 * it after that and the config's own timers land below it, where no
		 * sweep can ever reach them; record it before setup() and the sweep
		 * destroys the libdbus watches, leaving incoming D-Bus undispatched
		 * for good. */
		luaA_record_glib_source_baseline();
		luaA_loadrc();
		/* Emit screen::scanned AFTER rc.lua loads (matches AwesomeWM).
		 * This allows rc.lua handlers to be connected before scanned fires. */
		screen_emit_scanned();

		/* Emit client scanning signals - triggers awful.mouse to set up default mousebindings */
		client_emit_scanning();
		client_emit_scanned();

		/* Emit startup signal to initialize Lua modules (matches AwesomeWM) */
		luaA_emit_signal_global("startup");

		/* Test-instance hook: when running under the orchestrator, swap
		 * Mod4 -> Mod1 in user bindings if the outer compositor can't
		 * forward shortcuts. No-op when SOMEWM_TEST_NAME is unset. */
		if (getenv("SOMEWM_TEST_NAME")) {
			if (luaL_dostring(globalconf_L,
				"local ok, m = pcall(require, 'awful.test_marker'); "
				"if ok and m and m.apply then m.apply() end") != 0) {
				const char *err = lua_tostring(globalconf_L, -1);
				fprintf(stderr,
					"[test_marker] failed to apply: %s\n",
					err ? err : "(no error)");
				lua_pop(globalconf_L, 1);
			}
		}

		/* Ensure all drawables created during startup have their content
		 * pushed to scene buffers. This fixes the timing issue where wiboxes
		 * don't appear until an external event triggers some_refresh().
		 * In AwesomeWM, xcb_flush() sends everything immediately after config
		 * loads; in Wayland we need to explicitly refresh all drawables. */
		some_refresh();

		/* Compositor reached steady state: rc.lua loaded, screens scanned,
		 * clients managed, drawables pushed to scene. Subscribers can now
		 * safely spawn long-lived helpers, register tray hosts, etc.
		 * The flag lets luaA_hot_reload() re-emit for late subscribers
		 * after rc.lua reload (this branch only runs on cold boot). */
		globalconf.somewm_ready_seen = true;
		luaA_emit_signal_global("somewm::ready");
	}

	/* Now that the socket exists and the backend is started, run the startup command */
	if (startup_cmd) {
		int piperw[2];
		if (pipe(piperw) < 0)
			die("startup: pipe:");
		if ((child_pid = fork()) < 0)
			die("startup: fork:");
		if (child_pid == 0) {
			setsid();
			dup2(piperw[0], STDIN_FILENO);
			close(piperw[0]);
			close(piperw[1]);
			execl("/bin/sh", "/bin/sh", "-c", startup_cmd, NULL);
			die("startup: execl:");
		}
		dup2(piperw[1], STDOUT_FILENO);
		close(piperw[1]);
		close(piperw[0]);
	}

	/* Mark stdout as non-blocking to avoid the startup script
	 * causing somewm to freeze when a user neither closes stdin
	 * nor consumes standard input in his startup script */

	if (fd_set_nonblock(STDOUT_FILENO) < 0)
		close(STDOUT_FILENO);

	printstatus();

	/* At this point the outputs are initialized, choose initial selmon based on
	 * cursor position, and set default cursor image */
	selmon = xytomon(cursor->x, cursor->y);

	/* TODO hack to get cursor to display in its initial location (100, 100)
	 * instead of (0, 0) and then jumping. Still may not be fully
	 * initialized, as the image/coordinates are not transformed for the
	 * monitor when displayed here */
	wlr_cursor_warp_closest(cursor, NULL, cursor->x, cursor->y);
	wlr_cursor_set_xcursor(cursor, cursor_mgr, "default");

	/* ========================================================================
	 * RUN GLIB MAIN LOOP (Matches AwesomeWM Architecture)
	 * ========================================================================
	 *
	 * This replaces the manual event loop with GLib as the primary loop,
	 * using a custom poll function to handle the refresh cycle.
	 * Wayland events are integrated via a GSource.
	 *
	 * This is the SAME architecture as AwesomeWM:
	 * - GLib main loop is primary (g_main_loop_run)
	 * - Refresh cycle runs in the prepare phase (refresh_source_prepare)
	 * - Backend events (Wayland) integrated via GSource
	 * - D-Bus, timers, and other GLib sources work automatically
	 */

	/* Get Wayland event loop */
	loop = wl_display_get_event_loop(dpy);

	/* Run the refresh cycle in the prepare phase (see refresh_source_prepare).
	 * G_PRIORITY_HIGH so it is prepared before the default-priority timeout
	 * sources the refresh Lua may arm.
	 *
	 * Both this and the Wayland source are attached after the first config has
	 * loaded, on purpose: a refresh or a client event dispatched mid-config is
	 * worse than a late one. That puts them above the sweep's baseline, so
	 * they are exempted by hand instead. */
	GSource *refresh_source = g_source_new(&refresh_source_funcs, sizeof(GSource));
	g_source_set_priority(refresh_source, G_PRIORITY_HIGH);
	luaA_glib_source_protect(refresh_source);
	g_source_attach(refresh_source, NULL);

	/* Create and attach Wayland GSource to GLib main context */
	wayland_source = create_wayland_source(loop);
	if (!wayland_source) {
		fprintf(stderr, "FATAL: Failed to create Wayland source\n");
		exit(EXIT_FAILURE);
	}
	luaA_glib_source_protect(wayland_source);
	g_source_attach(wayland_source, NULL);  /* Attach to default context */

	/* Set custom poll function - THE critical integration point
	 * This ensures some_refresh() is called before every poll() syscall,
	 * matching AwesomeWM's a_glib_poll() pattern */
	g_main_context_set_poll_func(g_main_context_default(), &some_glib_poll);
	gettimeofday(&last_wakeup, NULL);

	/* Create and run GLib main loop (matches AwesomeWM) */
	globalconf.loop = g_main_loop_new(NULL, FALSE);

	/* Check stack before entering main loop (matches AwesomeWM's pattern) */
	if (globalconf_L && lua_gettop(globalconf_L) != 0) {
		fprintf(stderr, "WARNING: Stack not empty before main loop! %d items, this is a bug.\n",
		        lua_gettop(globalconf_L));
		luaA_dumpstack(globalconf_L);
		lua_settop(globalconf_L, 0);
	}

	wait_for_session_environment();
	notify_systemd_ready();

	g_main_loop_run(globalconf.loop);

	/* Cleanup */
	g_source_destroy(refresh_source);
	g_source_destroy(wayland_source);
	g_main_loop_unref(globalconf.loop);
	globalconf.loop = NULL;

	/* Close SIGCHLD pipe */
	if (sigchld_pipe[0] >= 0) {
		close(sigchld_pipe[0]);
		sigchld_pipe[0] = -1;
	}
	if (sigchld_pipe[1] >= 0) {
		close(sigchld_pipe[1]);
		sigchld_pipe[1] = -1;
	}
}

void
setcursor(struct wl_listener *listener, void *data)
{
	/* This event is raised by the seat when a client provides a cursor image */
	struct wlr_seat_pointer_request_set_cursor_event *event = data;
	/* If we're "grabbing" the cursor, don't use the client's image, we will
	 * restore it after "grabbing" sending a leave event, followed by a enter
	 * event, which will result in the client requesting set the cursor surface */
	if (cursor_mode != CurNormal && cursor_mode != CurPressed)
		return;
	/* This can be sent by any client, so we check to make sure this one
	 * actually has pointer focus first. If so, we can tell the cursor to
	 * use the provided surface as the cursor image. It will set the
	 * hardware cursor on the output that it's currently on and continue to
	 * do so as the cursor moves between outputs. */
	if (event->seat_client == seat->pointer_state.focused_client)
		wlr_cursor_set_surface(cursor, event->surface,
				event->hotspot_x, event->hotspot_y);
}

void
setcursorshape(struct wl_listener *listener, void *data)
{
	struct wlr_cursor_shape_manager_v1_request_set_shape_event *event = data;
	if (cursor_mode != CurNormal && cursor_mode != CurPressed)
		return;
	/* This can be sent by any client, so we check to make sure this one
	 * actually has pointer focus first. If so, we can tell the cursor to
	 * use the provided cursor shape. */
	if (event->seat_client == seat->pointer_state.focused_client)
		wlr_cursor_set_xcursor(cursor, cursor_mgr,
				wlr_cursor_shape_v1_name(event->shape));
}

/* setfloating() removed - floating state is now managed entirely by Lua property system.
 * Scene graph layer changes happen via arrange() when Lua updates property::floating.
 * This matches AwesomeWM's approach where C doesn't manage floating state. */

void
setfullscreen(Client *c, int fullscreen)
{
	c->fullscreen = fullscreen;
	if (!c->mon || !client_surface(c)->mapped)
		return;

	/* Fullscreen is mutually exclusive with maximized states */
	if (fullscreen && (c->maximized || c->maximized_horizontal || c->maximized_vertical)) {
		c->maximized = 0;
		c->maximized_horizontal = 0;
		c->maximized_vertical = 0;
		/* Clear XDG toplevel maximize state if applicable */
		if (c->client_type == XDGShell && c->surface.xdg->toplevel)
			wlr_xdg_toplevel_set_maximized(c->surface.xdg->toplevel, 0);
	}

	c->bw = fullscreen ? 0 : get_border_width();
	client_set_fullscreen_internal(c, fullscreen);
	wlr_scene_node_reparent(&c->scene->node, layers[c->fullscreen ? LyrFS : LyrTile]);

	struct wlr_box old_geometry = c->geometry;

	if (fullscreen) {
		c->prev = c->geometry;
		resize(c, c->mon->m, 0);
	} else {
		/* restore previous size instead of arrange for floating windows since
		 * client positions are set by the user and cannot be recalculated */
		resize(c, c->prev, 0);
	}
	/* Sync emit: property::fullscreen handlers (update_implicitly_floating,
	 * arrange_prop_nf) must run before the arrange(c->mon) below.
	 * Geometry signals mirror client_resize_do (objects/client.c) so the
	 * xdg-shell request_fullscreen path is observable to property::geometry
	 * subscribers, matching the Lua-side client_set_fullscreen path. */
	lua_State *L = globalconf_get_lua_State();
	if (L) {
		luaA_object_push(L, c);
		luaA_object_emit_signal(L, -1, "property::fullscreen", 0);
		if (!AREA_EQUAL(old_geometry, c->geometry)) {
			luaA_object_emit_signal(L, -1, "property::geometry", 0);
			if (old_geometry.x != c->geometry.x || old_geometry.y != c->geometry.y) {
				luaA_object_emit_signal(L, -1, "property::position", 0);
				if (old_geometry.x != c->geometry.x)
					luaA_object_emit_signal(L, -1, "property::x", 0);
				if (old_geometry.y != c->geometry.y)
					luaA_object_emit_signal(L, -1, "property::y", 0);
			}
			if (old_geometry.width != c->geometry.width || old_geometry.height != c->geometry.height) {
				luaA_object_emit_signal(L, -1, "property::size", 0);
				if (old_geometry.width != c->geometry.width)
					luaA_object_emit_signal(L, -1, "property::width", 0);
				if (old_geometry.height != c->geometry.height)
					luaA_object_emit_signal(L, -1, "property::height", 0);
			}
		}
		lua_pop(L, 1);
	}

	arrange(c->mon);
	printstatus();

	/* Refresh stacking order (fullscreen layer changes) */
	stack_refresh();
}

void
setmon(Client *c, Monitor *m, uint32_t newtags)
{
	Monitor *oldmon = c->mon;
	screen_t *old_screen;
	lua_State *L;

	if (oldmon == m)
		return;

	wlr_log(WLR_ERROR, "[HOTPLUG] setmon: client=%s old=%s new=%s",
		client_get_title(c) ? client_get_title(c) : "?",
		oldmon ? oldmon->wlr_output->name : "NULL",
		m ? m->wlr_output->name : "NULL");

	L = globalconf_get_lua_State();
	old_screen = c->screen;  /* Capture before update */

	c->mon = m;
	c->prev = c->geometry;

	/* Update c->screen to match c->mon for Lua property access */
	c->screen = luaA_screen_get_by_monitor(L, m);

	/* Emit property::screen signal if screen changed (AwesomeWM pattern).
	 * This triggers Lua tag management (awful/tag.lua) to assign client
	 * to tags on the new screen via request::tag signal. */
	if (c->screen != old_screen) {
		luaA_object_push(L, c);
		if (old_screen != NULL)
			luaA_object_push(L, old_screen);
		else
			lua_pushnil(L);
		luaA_object_emit_signal(L, -2, "property::screen", 1);
		lua_pop(L, 1);
	}

	if (c->toplevel_handle) {
		if (oldmon && oldmon->wlr_output)
			wlr_foreign_toplevel_handle_v1_output_leave(c->toplevel_handle, oldmon->wlr_output);
		if (m && m->wlr_output)
			wlr_foreign_toplevel_handle_v1_output_enter(c->toplevel_handle, m->wlr_output);
	}

	/* Scene graph sends surface leave/enter events on move and resize */
	if (oldmon)
		arrange(oldmon);
	if (m) {
		/* Make sure window actually overlaps with the monitor */
		resize(c, c->geometry, 0);
		/* Tags managed by Lua/arrays, no c->tags assignment needed */
		/* Mark that client visibility needs refresh when moving monitors */
		banning_need_update();
		setfullscreen(c, c->fullscreen); /* This will call arrange(c->mon) */
		/* Note: setfloating() removed - Lua manages floating state via property system */
	}
	/* Note: focusclient() removed - Lua handles focus via request::activate signals */
}

void
setpsel(struct wl_listener *listener, void *data)
{
	/* This event is raised by the seat when a client wants to set the selection,
	 * usually when the user copies something. wlroots allows compositors to
	 * ignore such requests if they so choose, but in somewm we always honor them
	 */
	struct wlr_seat_request_set_primary_selection_event *event = data;
	wlr_seat_set_primary_selection(seat, event->source, event->serial);
}

void
setsel(struct wl_listener *listener, void *data)
{
	/* This event is raised by the seat when a client wants to set the selection,
	 * usually when the user copies something. wlroots allows compositors to
	 * ignore such requests if they so choose, but in somewm we always honor them
	 */
	struct wlr_seat_request_set_selection_event *event = data;
	wlr_seat_set_selection(seat, event->source, event->serial);
}

void
setup(void)
{
	int i, sig[] = {SIGCHLD, SIGPIPE};
	struct sigaction sa = {.sa_flags = SA_RESTART, .sa_handler = handlesig};
	sigemptyset(&sa.sa_mask);

	/* Capture and unset NOTIFY_SOCKET after ensure_lgi_guard()'s possible
	 * re-exec and before spawning XWayland, env export, rc.lua, or startup_cmd. */
	sd_notify_capture_env(notify_socket_path, sizeof(notify_socket_path));

	/* Setup pipe for SIGCHLD processing (AwesomeWM pattern).
	 * The signal handler writes to the pipe, and a GLib IO watch
	 * reads from it and calls reap_children(). */
	if (pipe2(sigchld_pipe, O_NONBLOCK | O_CLOEXEC) < 0)
		die("failed to create SIGCHLD pipe");

	/* Setup GLib watch for SIGCHLD pipe */
	g_unix_fd_add(sigchld_pipe[0], G_IO_IN, reap_children, NULL);

	/* SIGINT/SIGTERM quit via GLib's unix-signal source: the callback runs in
	 * main-loop context and stops g_main_loop_run() cleanly (AwesomeWM's
	 * exit_on_signal pattern). A bare sigaction handler could only call
	 * wl_display_terminate(), a no-op here since the GLib loop is primary. */
	g_unix_signal_add(SIGINT, quit_on_signal, NULL);
	g_unix_signal_add(SIGTERM, quit_on_signal, NULL);

	for (i = 0; i < (int)LENGTH(sig); i++)
		sigaction(sig[i], &sa, NULL);
	wlr_log_init(globalconf.log_level, NULL);


	/* The Wayland display is managed by libwayland. It handles accepting
	 * clients from the Unix socket, manging Wayland globals, and so on. */
	dpy = wl_display_create();
	event_loop = wl_display_get_event_loop(dpy);

	/* The backend is a wlroots feature which abstracts the underlying input and
	 * output hardware. The autocreate option will choose the most suitable
	 * backend based on the current environment, such as opening an X11 window
	 * if an X11 server is running. */
	if (!(backend = wlr_backend_autocreate(event_loop, &session)))
		die("couldn't create backend");

	/* When running nested under another Wayland compositor, ask the host
	 * to forward keyboard shortcuts so the user's Mod4 combos hit this
	 * compositor instead of the outer one. No-op for non-nested backends. */
	nested_inhibitor_init(backend);

	/* Initialize the scene graph used to lay out windows */
	scene = wlr_scene_create();
	root_bg = wlr_scene_rect_create(&scene->tree, 0, 0, globalconf.appearance.rootcolor);
	for (i = 0; i < NUM_LAYERS; i++)
		layers[i] = wlr_scene_tree_create(&scene->tree);
	drag_icon = wlr_scene_tree_create(&scene->tree);
	wlr_scene_node_place_below(&drag_icon->node, &layers[LyrBlock]->node);

	/* Autocreates a renderer, either Pixman, GLES2 or Vulkan for us. The user
	 * can also specify a renderer using the WLR_RENDERER env var.
	 * The renderer is responsible for defining the various pixel formats it
	 * supports for shared memory, this configures that for clients. */
	if (!(drw = wlr_renderer_autocreate(backend)))
		die("couldn't create renderer\n"
			"Try setting WLR_RENDERER=gles2 or WLR_RENDERER=pixman\n"
			"Run with WLR_DEBUG=1 for more details");
	wl_signal_add(&drw->events.lost, &gpu_reset);

	/* Create shm, drm and linux_dmabuf interfaces by ourselves.
	 * The simplest way is to call:
	 *      wlr_renderer_init_wl_display(drw);
	 * but we need to create the linux_dmabuf interface manually to integrate it
	 * with wlr_scene. */
	wlr_renderer_init_wl_shm(drw, dpy);

	if (wlr_renderer_get_texture_formats(drw, WLR_BUFFER_CAP_DMABUF)) {
		wlr_drm_create(dpy, drw);
		wlr_scene_set_linux_dmabuf_v1(scene,
				wlr_linux_dmabuf_v1_create_with_renderer(dpy, 5, drw));
	}

	{
		int drm_fd;
		if ((drm_fd = wlr_renderer_get_drm_fd(drw)) >= 0 && drw->features.timeline
				&& backend->features.timeline)
			wlr_linux_drm_syncobj_manager_v1_create(dpy, 1, drm_fd);
	}

	/* Autocreates an allocator for us.
	 * The allocator is the bridge between the renderer and the backend. It
	 * handles the buffer creation, allowing wlroots to render onto the
	 * screen */
	if (!(alloc = wlr_allocator_autocreate(backend, drw)))
		die("couldn't create allocator");

	/* This creates some hands-off wlroots interfaces. The compositor is
	 * necessary for clients to allocate surfaces and the data device manager
	 * handles the clipboard. Each of these wlroots interfaces has room for you
	 * to dig your fingers in and play with their behavior if you want. Note that
	 * the clients cannot set the selection directly without compositor approval,
	 * see the setsel() function. */
	compositor = wlr_compositor_create(dpy, 6, drw);
	wlr_subcompositor_create(dpy);
	wlr_data_device_manager_create(dpy);
	wlr_export_dmabuf_manager_v1_create(dpy);
	wlr_screencopy_manager_v1_create(dpy);
	/* xdg-desktop-portal-wlr prefers this over screencopy. Through screencopy
	 * alone, its screen shares stopped after the first frame. */
	wlr_ext_image_copy_capture_manager_v1_create(dpy, 1);
	wlr_ext_output_image_capture_source_manager_v1_create(dpy, 1);
	wlr_data_control_manager_v1_create(dpy);
	wlr_primary_selection_v1_device_manager_create(dpy);
	wlr_viewporter_create(dpy);
	wlr_single_pixel_buffer_manager_v1_create(dpy);
	wlr_fractional_scale_manager_v1_create(dpy, 1);
	COMPAT_PRESENTATION_CREATE(dpy, backend);
	wlr_alpha_modifier_v1_create(dpy);
	pointer_gestures = wlr_pointer_gestures_v1_create(dpy);

	/* Initializes the interface used to implement urgency hints */
	activation = wlr_xdg_activation_v1_create(dpy);
	wl_signal_add(&activation->events.request_activate, &request_activate);

	wlr_scene_set_gamma_control_manager_v1(scene, wlr_gamma_control_manager_v1_create(dpy));

	power_mgr = wlr_output_power_manager_v1_create(dpy);
	wl_signal_add(&power_mgr->events.set_mode, &output_power_mgr_set_mode);

	/* Creates an output layout, which is a wlroots utility for working with an
	 * arrangement of screens in a physical layout. */
	output_layout = wlr_output_layout_create(dpy);
	wl_signal_add(&output_layout->events.change, &layout_change);

    wlr_xdg_output_manager_v1_create(dpy, output_layout);

	/* Configure a listener to be notified when new outputs are available on the
	 * backend. */
	wl_list_init(&mons);
	wl_list_init(&tracked_pointers);
	wl_list_init(&tracked_tablets);
	wl_list_init(&tracked_tablet_pads);
	wl_list_init(&tracked_tablet_tools);
	wl_list_init(&tracked_touches);
	wl_signal_add(&backend->events.new_output, &new_output);

	/* Set up our client lists, the xdg-shell and the layer-shell. The xdg-shell is a
	 * Wayland protocol which is used for application windows. For more
	 * detail on shells, refer to the article:
	 *
	 * https://drewdevault.com/2018/07/29/Wayland-shells.html
	 */

	xdg_shell = wlr_xdg_shell_create(dpy, 6);
	wl_signal_add(&xdg_shell->events.new_toplevel, &new_xdg_toplevel);
	wl_signal_add(&xdg_shell->events.new_popup, &new_xdg_popup);

	layer_shell = wlr_layer_shell_v1_create(dpy, 3);
	wl_signal_add(&layer_shell->events.new_surface, &new_layer_surface);

	idle_notifier = wlr_idle_notifier_v1_create(dpy);

	idle_inhibit_mgr = wlr_idle_inhibit_v1_create(dpy);
	wl_signal_add(&idle_inhibit_mgr->events.new_inhibitor, &new_idle_inhibitor);

	session_lock_mgr = wlr_session_lock_manager_v1_create(dpy);
	wl_signal_add(&session_lock_mgr->events.new_lock, &new_session_lock);
	locked_bg = wlr_scene_rect_create(layers[LyrBlock], sgeom.width, sgeom.height,
			(float [4]){0.1f, 0.1f, 0.1f, 1.0f});
	wlr_scene_node_set_enabled(&locked_bg->node, 0);

	/* Use decoration protocols to negotiate server-side decorations */
	wlr_server_decoration_manager_set_default_mode(
			wlr_server_decoration_manager_create(dpy),
			WLR_SERVER_DECORATION_MANAGER_MODE_SERVER);
	xdg_decoration_mgr = wlr_xdg_decoration_manager_v1_create(dpy);
	wl_signal_add(&xdg_decoration_mgr->events.new_toplevel_decoration, &new_xdg_decoration);

	pointer_constraints = wlr_pointer_constraints_v1_create(dpy);
	wl_signal_add(&pointer_constraints->events.new_constraint, &new_pointer_constraint);

	shortcuts_inhibit_mgr = wlr_keyboard_shortcuts_inhibit_v1_create(dpy);
	wl_signal_add(&shortcuts_inhibit_mgr->events.new_inhibitor, &new_shortcuts_inhibitor);

	relative_pointer_mgr = wlr_relative_pointer_manager_v1_create(dpy);

	/* Foreign toplevel management - allows external tools like rofi to
	 * list windows and request actions (activate, close, etc.) */
	foreign_toplevel_mgr = wlr_foreign_toplevel_manager_v1_create(dpy);

	/*
	 * Creates a cursor, which is a wlroots utility for tracking the cursor
	 * image shown on screen.
	 */
	cursor = wlr_cursor_create();
	wlr_cursor_attach_output_layout(cursor, output_layout);

	/* Creates an xcursor manager, another wlroots utility which loads up
	 * Xcursor themes to source cursor images from and makes sure that cursor
	 * images are available at all scale factors on the screen (necessary for
	 * HiDPI support). Scaled cursors will be loaded with each output. */
	const char *cursor_theme = getenv("XCURSOR_THEME");
	const char *cursor_size_str = getenv("XCURSOR_SIZE");
	int cursor_size = 24;
	if (cursor_size_str) {
		int parsed = atoi(cursor_size_str);
		if (parsed > 0) {
			cursor_size = parsed;
		}
	}
	cursor_mgr = wlr_xcursor_manager_create(cursor_theme, cursor_size);

	/*
	 * wlr_cursor *only* displays an image on screen. It does not move around
	 * when the pointer moves. However, we can attach input devices to it, and
	 * it will generate aggregate events for all of them. In these events, we
	 * can choose how we want to process them, forwarding them to clients and
	 * moving the cursor around. More detail on this process is described in
	 * https://drewdevault.com/2018/07/17/Input-handling-in-wlroots.html
	 *
	 * And more comments are sprinkled throughout the notify functions above.
	 */
	wl_signal_add(&cursor->events.motion, &cursor_motion);
	wl_signal_add(&cursor->events.motion_absolute, &cursor_motion_absolute);
	wl_signal_add(&cursor->events.button, &cursor_button);
	wl_signal_add(&cursor->events.axis, &cursor_axis);
	wl_signal_add(&cursor->events.frame, &cursor_frame);

	wl_signal_add(&cursor->events.swipe_begin, &gesture_swipe_begin);
	wl_signal_add(&cursor->events.swipe_update, &gesture_swipe_update);
	wl_signal_add(&cursor->events.swipe_end, &gesture_swipe_end);
	wl_signal_add(&cursor->events.pinch_begin, &gesture_pinch_begin);
	wl_signal_add(&cursor->events.pinch_update, &gesture_pinch_update);
	wl_signal_add(&cursor->events.pinch_end, &gesture_pinch_end);
	wl_signal_add(&cursor->events.hold_begin, &gesture_hold_begin);
	wl_signal_add(&cursor->events.hold_end, &gesture_hold_end);

	cursor_shape_mgr = wlr_cursor_shape_manager_v1_create(dpy, 1);
	wl_signal_add(&cursor_shape_mgr->events.request_set_shape, &request_set_cursor_shape);

	/*
	 * Configures a seat, which is a single "seat" at which a user sits and
	 * operates the computer. This conceptually includes up to one keyboard,
	 * pointer, touch, and drawing tablet device. We also rig up a listener to
	 * let us know when new input devices are available on the backend.
	 */
	wl_signal_add(&backend->events.new_input, &new_input_device);
	virtual_keyboard_mgr = wlr_virtual_keyboard_manager_v1_create(dpy);
	wl_signal_add(&virtual_keyboard_mgr->events.new_virtual_keyboard,
			&new_virtual_keyboard);
	virtual_pointer_mgr = wlr_virtual_pointer_manager_v1_create(dpy);
    wl_signal_add(&virtual_pointer_mgr->events.new_virtual_pointer,
            &new_virtual_pointer);

	seat = wlr_seat_create(dpy, "seat0");
	wl_signal_add(&seat->events.request_set_cursor, &request_cursor);
	wl_signal_add(&seat->events.request_set_selection, &request_set_sel);
	wl_signal_add(&seat->events.request_set_primary_selection, &request_set_psel);
	wl_signal_add(&seat->events.request_start_drag, &request_start_drag);
	wl_signal_add(&seat->events.start_drag, &start_drag);
	tablet_v2_mgr = wlr_tablet_v2_create(dpy);

	/* Initialize runtime configuration with C defaults (before Lua loads).
	 * These defaults provide sane fallbacks if rc.lua doesn't set values.
	 * Lua can override any of these via beautiful.* or awesome.* properties.
	 */

	/* Appearance defaults (from config.h) */
	globalconf.appearance.border_width = 1;
	globalconf.appearance.rootcolor[0] = 0x22/255.0f;
	globalconf.appearance.rootcolor[1] = 0x22/255.0f;
	globalconf.appearance.rootcolor[2] = 0x22/255.0f;
	globalconf.appearance.rootcolor[3] = 1.0f;
	globalconf.appearance.bordercolor[0] = 0x44/255.0f;
	globalconf.appearance.bordercolor[1] = 0x44/255.0f;
	globalconf.appearance.bordercolor[2] = 0x44/255.0f;
	globalconf.appearance.bordercolor[3] = 1.0f;
	globalconf.appearance.focuscolor[0] = 0x00/255.0f;
	globalconf.appearance.focuscolor[1] = 0x55/255.0f;
	globalconf.appearance.focuscolor[2] = 0x77/255.0f;
	globalconf.appearance.focuscolor[3] = 1.0f;
	globalconf.appearance.urgentcolor[0] = 1.0f;
	globalconf.appearance.urgentcolor[1] = 0.0f;
	globalconf.appearance.urgentcolor[2] = 0.0f;
	globalconf.appearance.urgentcolor[3] = 1.0f;
	globalconf.appearance.fullscreen_bg[0] = 0.0f;
	globalconf.appearance.fullscreen_bg[1] = 0.0f;
	globalconf.appearance.fullscreen_bg[2] = 0.0f;
	globalconf.appearance.fullscreen_bg[3] = 1.0f;
	globalconf.appearance.bypass_surface_visibility = 0;  /* Idle inhibitors only when visible */

	/* Shadow defaults (disabled by default, theme enables via beautiful.shadow_*) */
	globalconf.shadow.client.enabled = false;
	globalconf.shadow.client.radius = 12;
	globalconf.shadow.client.offset_x = -15;
	globalconf.shadow.client.offset_y = -15;
	globalconf.shadow.client.opacity = 0.75f;
	globalconf.shadow.client.color[0] = 0.0f;  /* Black */
	globalconf.shadow.client.color[1] = 0.0f;
	globalconf.shadow.client.color[2] = 0.0f;
	globalconf.shadow.client.color[3] = 1.0f;
	globalconf.shadow.client.clip_directional = true;
	/* Drawin defaults (same as client initially) */
	globalconf.shadow.drawin = globalconf.shadow.client;

	/* Keyboard defaults (NULL = system defaults) */
	globalconf.keyboard.xkb_layout = NULL;
	globalconf.keyboard.xkb_variant = NULL;
	globalconf.keyboard.xkb_options = NULL;
	globalconf.keyboard.xkb_model = NULL;
	globalconf.keyboard.xkb_rules = NULL;
	globalconf.keyboard.repeat_rate = 25;
	globalconf.keyboard.repeat_delay = 600;

	/* Input device defaults (-1 = use device default) */
	globalconf.input.tap_to_click = -1;
	globalconf.input.tap_and_drag = -1;
	globalconf.input.drag_lock = -1;
	globalconf.input.natural_scrolling = -1;
	globalconf.input.disable_while_typing = -1;
	globalconf.input.left_handed = -1;
	globalconf.input.middle_button_emulation = -1;
	globalconf.input.scroll_method = NULL;  /* String property - set via Lua */
	globalconf.input.click_method = NULL;   /* String property - set via Lua */
	globalconf.input.send_events_mode = NULL;  /* String property - set via Lua */
	globalconf.input.accel_profile = NULL;  /* String property - set via Lua */
	globalconf.input.accel_speed = 0.0;
	globalconf.input.tap_button_map = NULL;  /* String property - set via Lua */
	globalconf.input.clickfinger_button_map = NULL;  /* String property - set via Lua */

	globalconf.input.tool_mode = NULL;  /* Rule-only tablet tool property */
	globalconf.input.emulate_pointer = 1;  /* touch: synthesize pointer clicks for
	                                         * clients that never bound wl_touch */
	globalconf.input.map_to_output_list = NULL;  /* Rule-only tablet property */
	globalconf.input.map_to_output_count = 0;
	globalconf.input.map_from_region_set = false;
	globalconf.input.map_from_region_x1 = 0.0;
	globalconf.input.map_from_region_y1 = 0.0;
	globalconf.input.map_from_region_x2 = 0.0;
	globalconf.input.map_from_region_y2 = 0.0;
	globalconf.input.map_to_region_set = false;
	globalconf.input.map_to_region_x1 = 0.0;
	globalconf.input.map_to_region_y1 = 0.0;
	globalconf.input.map_to_region_x2 = 0.0;
	globalconf.input.map_to_region_y2 = 0.0;

	/* Default for dpms wakeup triggering from input events */
	globalconf.dpms_ignore_activity = false;

	/* Logging defaults (only set if not already set by -d flag) */
	if (globalconf.log_level == 0)
		globalconf.log_level = 1;  /* WLR_ERROR - can be changed via -d flag or awesome.log_level */

	kb_group = createkeyboardgroup();
	wl_list_init(&kb_group->destroy.link);

	/* The cursor and the group keyboard exist regardless of physical devices,
	 * so advertise both capabilities once here. Waiting for a device event
	 * leaves them at zero on headless backends and clients can bind neither
	 * wl_pointer nor wl_keyboard. Touch is advertised unconditionally too,
	 * for the same reason (a bound wl_touch that never fires costs nothing,
	 * but toggling capabilities at runtime is fragile). */
	wlr_seat_set_capabilities(seat,
		WL_SEAT_CAPABILITY_POINTER | WL_SEAT_CAPABILITY_KEYBOARD
		| WL_SEAT_CAPABILITY_TOUCH);

	output_mgr = wlr_output_manager_v1_create(dpy);
	wl_signal_add(&output_mgr->events.apply, &output_mgr_apply);
	wl_signal_add(&output_mgr->events.test, &output_mgr_test);

	/* Make sure XWayland clients don't connect to the parent X server,
	 * e.g when running in the x11 backend or the wayland backend and the
	 * compositor has Xwayland support */
	unsetenv("DISPLAY");
#ifdef XWAYLAND
	/*
	 * Initialise the XWayland X server.
	 * It will be started when the first X client is started.
	 */
	if ((xwayland = wlr_xwayland_create(dpy, compositor, 1))) {
		wl_signal_add(&xwayland->events.ready, &xwayland_ready);
		wl_signal_add(&xwayland->events.new_surface, &new_xwayland_surface);

		setenv("DISPLAY", xwayland->display_name, 1);
	} else {
		fprintf(stderr, "failed to setup XWayland X server, continuing without it\n");
	}
#endif

	luaA_init();

	/* Initialize animation subsystem. The handle metatable is registered per
	 * state by luaA_register_state, so only the event-loop side is set up here. */
	animation_init(event_loop);

	/* Initialize wallpaper cache (must be AFTER luaA_init which zeroes globalconf) */
	wallpaper_cache_init();

	/* Initialize D-Bus for notifications (AwesomeWM compatibility) */
	a_dbus_init();

	/* Initialize IPC socket for CLI commands */
	if (ipc_init(event_loop) < 0)
		fprintf(stderr, "Warning: Failed to initialize IPC socket\n");
}

void
spawn(const Arg *arg)
{
	if (fork() == 0) {
		dup2(STDERR_FILENO, STDOUT_FILENO);
		setsid();
		execvp(((char **)arg->v)[0], (char **)arg->v);
		die("somewm: execvp %s failed:", ((char **)arg->v)[0]);
	}
}

void
startdrag(struct wl_listener *listener, void *data)
{
	struct wlr_drag *drag = data;

	/* Listen for drag destroy to refocus after drag ends.
	 * wlroots clears seat->drag BEFORE emitting this signal,
	 * so focusclient() will properly update border colors. */
	LISTEN_STATIC(&drag->events.destroy, destroydrag);

	if (!drag->icon)
		return;

	drag->icon->data = &wlr_scene_drag_icon_create(drag_icon, drag->icon)->node;
	LISTEN_STATIC(&drag->icon->events.destroy, destroydragicon);
}

void
swapstack(const Arg *arg)
{
	Client *sel = focustop(selmon);
	int sel_idx = -1;
	int target_idx = -1;
	int i;
	Client *tmp;
	lua_State *L;

	if (!sel)
		return;

	if (globalconf.clients.len < 2)
		return;

	/* Find sel's position in clients array */
	for (i = 0; i < globalconf.clients.len; i++) {
		if (globalconf.clients.tab[i] == sel) {
			sel_idx = i;
			break;
		}
	}

	if (sel_idx == -1)
		return; /* Should never happen */

	/* Find next/prev client on selected tags */
	if (arg->i > 0) {
		/* Search forward */
		for (i = sel_idx + 1; i < globalconf.clients.len; i++) {
			if (client_on_selected_tags(globalconf.clients.tab[i])) {
				target_idx = i;
				break;
			}
		}
	} else {
		/* Search backward */
		for (i = sel_idx - 1; i >= 0; i--) {
			if (client_on_selected_tags(globalconf.clients.tab[i])) {
				target_idx = i;
				break;
			}
		}
	}

	if (target_idx == -1)
		return; /* No client found to swap with */

	/* Swap the two clients in the array */
	tmp = globalconf.clients.tab[sel_idx];
	globalconf.clients.tab[sel_idx] = globalconf.clients.tab[target_idx];
	globalconf.clients.tab[target_idx] = tmp;

	/* Emit signals (matches AwesomeWM swap()) */
	L = globalconf_get_lua_State();
	if (L) {
		Client *c = globalconf.clients.tab[target_idx]; /* original sel */
		Client *swap = globalconf.clients.tab[sel_idx]; /* original target */

		luaA_class_emit_signal(L, &client_class, "list", 0);

		/* First swapped signal on c (is_source=true) */
		luaA_object_push(L, c);
		luaA_object_push(L, swap);
		lua_pushboolean(L, true);
		luaA_object_emit_signal(L, -4, "swapped", 2);

		/* Second swapped signal on swap (is_source=false) */
		luaA_object_push(L, swap);
		luaA_object_push(L, c);
		lua_pushboolean(L, false);
		luaA_object_emit_signal(L, -3, "swapped", 2);
	}

	arrange(selmon);
}

void
tagmon(const Arg *arg)
{
	Client *sel = focustop(selmon);
	if (sel) {
		setmon(sel, dirtomon(arg->i), 0);
		focus_restore(selmon);
	}
}

void
togglefloating(const Arg *arg)
{
	Client *sel = focustop(selmon);
	lua_State *L;
	int is_floating;

	/* return if fullscreen */
	if (!sel || sel->fullscreen)
		return;

	/* Call Lua to toggle floating: awful.client.floating.toggle(c)
	 * This matches AwesomeWM's approach where C doesn't manage floating state */
	L = globalconf_get_lua_State();
	if (!L)
		return;

	/* Push client */
	luaA_object_push(L, sel);

	/* Get current floating state */
	lua_getfield(L, -1, "floating");
	is_floating = lua_toboolean(L, -1);
	lua_pop(L, 1);

	/* Set new floating state */
	lua_pushboolean(L, !is_floating);
	lua_setfield(L, -2, "floating");

	lua_pop(L, 1); /* pop client */
}

void
unlocksession(struct wl_listener *listener, void *data)
{
	SessionLock *lock = wl_container_of(listener, lock, unlock);
	destroylock(lock, 1);
}

void
unmaplayersurfacenotify(struct wl_listener *listener, void *data)
{
	LayerSurface *l = wl_container_of(listener, l, unmap);

	l->mapped = 0;
	wlr_scene_node_set_enabled(&l->scene->node, 0);
	if (l == exclusive_focus)
		exclusive_focus = NULL;

	if (l->layer_surface && l->layer_surface->surface && l->layer_surface->output)
		wlr_surface_send_leave(l->layer_surface->surface, l->layer_surface->output);

	if (l->layer_surface->output && (l->mon = l->layer_surface->output->data))
		arrangelayers(l->mon);

	/* Emit request::unmanage signal if we have a Lua object */
	if (l->lua_object && globalconf_L) {
		layer_surface_emit_unmanage(l->lua_object);
	}

	/* Restore focus via Lua history on the layer surface's monitor */
	focus_restore(l->mon ? l->mon : selmon);

	motionnotify(0, NULL, 0, 0, 0, 0);
}

void
unmapnotify(struct wl_listener *listener, void *data)
{
	/* Called when the surface is unmapped, and should no longer be shown. */
	Client *c = wl_container_of(listener, c, unmap);

	/* Safety: If scene was never created (mapnotify failed), nothing to clean up */
	if (!c->scene) {
		return;
	}

	/* Safety: If Lua destroyed during cleanup, skip Lua-dependent operations */
	if (!globalconf_L) {
		client_scene_node_destroy(c);
		return;
	}

	luaA_emit_signal_global("client::unmap");

	if (c->toplevel_handle) {
		wl_list_remove(&c->foreign_request_activate.link);
		wl_list_remove(&c->foreign_request_close.link);
		wl_list_remove(&c->foreign_request_fullscreen.link);
		wl_list_remove(&c->foreign_request_maximize.link);
		wl_list_remove(&c->foreign_request_minimize.link);
		wlr_foreign_toplevel_handle_v1_destroy(c->toplevel_handle);
		c->toplevel_handle = NULL;
	}

	/* Clear seat keyboard focus to prevent focusclient() from trying to
	 * deactivate this surface during focus restoration. The XDG surface
	 * is already uninitialized by the time unmapnotify fires, so any
	 * wlr_xdg_toplevel_set_activated() call would assert. */
	if (globalconf.focus.client == c
			&& seat->keyboard_state.focused_surface == client_surface(c))
		wlr_seat_keyboard_clear_focus(seat);

	if (client_is_unmanaged(c)) {
		/* Unmanaged clients never reach client_unmanage(), so clear the
		 * focus pointer here: the scene is destroyed below and a later
		 * focusclient() would touch its freed borders. focusclient() skips
		 * unmanaged clients, so they never got a "focus" signal and there
		 * is no "unfocus" to emit. */
		if (globalconf.focus.client == c) {
			globalconf.focus.client = NULL;
			globalconf.focus.need_update = true;
		}
		if (c == exclusive_focus) {
			exclusive_focus = NULL;
			focus_restore(c->mon ? c->mon : selmon);
		}
	} else {
		/* AwesomeWM pattern: call client_unmanage() from unmapnotify.
		 * This emits request::unmanage while c->screen is still valid,
		 * allowing Lua's check_focus_delayed to restore focus properly.
		 * It also calls client_unfocus() while the client is still focused,
		 * which is what emits "unfocus" + property::active=false.
		 * destroynotify() will see client already removed from array and skip. */
		client_unmanage(c, CLIENT_UNMANAGE_UNMAP);
#ifdef XWAYLAND
		if (c->client_type == X11)
			wl_list_insert(&unmapped_clients, &c->unmapped_link);
#endif
	}

	/* Remove commit listener before destroying scene - only registered for XDG clients.
	 * Must be done before surface destruction as wlroots asserts listener lists are empty. */
	if (c->client_type == XDGShell) {
		wl_list_remove(&c->commit.link);
	}

	client_scene_node_destroy(c);

	/* Clear titlebar scene buffer pointers - they were children of c->scene
	 * and are now freed. Prevents use-after-free in refresh callbacks. */
	for (client_titlebar_t bar = CLIENT_TITLEBAR_TOP; bar < CLIENT_TITLEBAR_COUNT; bar++) {
		c->titlebar[bar].scene_buffer = NULL;
	}

	printstatus();
	motionnotify(0, NULL, 0, 0, 0, 0);
}

void
updatemons(struct wl_listener *listener, void *data)
{
	/*
	 * Called whenever the output layout changes: adding or removing a
	 * monitor, changing an output's mode or position, etc. This is where
	 * the change officially happens and we update geometry, window
	 * positions, focus, and the stored configuration in wlroots'
	 * output-manager implementation.
	 */
	/* Guard against re-entrancy: wlr_output_layout_remove/add_auto below
	 * emit layout::change which would call us again, causing
	 * use-after-free in wlroots output_layout_add().
	 * Also used by cleanupmon() to prevent updatemons during output destruction. */
	if (in_updatemons) {
		updatemons_pending = 1;
		return;
	}
	in_updatemons = 1;

	struct wlr_output_configuration_v1 *config
			= wlr_output_configuration_v1_create();
	Client *c;
	struct wlr_output_configuration_head_v1 *config_head;
	Monitor *m;

	/* Add disabled monitors to the config. For those still in the layout
	 * (transitioning to disabled), properly remove the screen and close.
	 * Already-disabled monitors just get a config_head so output manager
	 * clients (wlr-randr, wlopm, kanshi) can still see and re-enable
	 * them. Fixes #269. */
	wl_list_for_each(m, &mons, link) {
		if (m->wlr_output->enabled || m->asleep)
			continue;
		config_head = wlr_output_configuration_head_v1_create(config, m->wlr_output);
		config_head->state.enabled = 0;
		if (wlr_output_layout_get(output_layout, m->wlr_output)) {
			wlr_log(WLR_ERROR, "[HOTPLUG] updatemons disable: %s",
				m->wlr_output->name);

			/* Properly remove the screen object so Lua tears down
			 * tags/wibars. On re-enable, a fresh screen is created
			 * and screen_added triggers request::desktop_decoration. */
			if (globalconf_L) {
				screen_t *screen = luaA_screen_get_by_monitor(globalconf_L, m);
				if (screen) {
					screen_t *old_primary = luaA_screen_get_primary_screen(globalconf_L);
					bool was_primary = (old_primary == screen);

					screen_removed(globalconf_L, screen);
					luaA_screen_emit_viewports(globalconf_L);

					if (was_primary) {
						screen_t *new_primary = luaA_screen_get_primary_screen(globalconf_L);
						if (new_primary && new_primary != screen)
							luaA_screen_emit_primary_changed(globalconf_L, new_primary);
					}
				}

				/* Emit property::screen on output (screen→nil) */
				if (m->output) {
					luaA_object_push(globalconf_L, m->output);
					luaA_object_emit_signal(globalconf_L, -1, "property::screen", 0);
					lua_pop(globalconf_L, 1);
				}
			}

			/* Remove this output from the layout to avoid cursor enter inside it */
			wlr_output_layout_remove(output_layout, m->wlr_output);
			closemon(m);
			m->m = m->w = (struct wlr_box){0};
		}
	}
	/* Insert outputs that need to */
	wl_list_for_each(m, &mons, link) {
		if (m->wlr_output->enabled
				&& !wlr_output_layout_get(output_layout, m->wlr_output))
			wlr_output_layout_add_auto(output_layout, m->wlr_output);
	}

	/* Now that we update the output layout we can get its box */
	wlr_output_layout_get_box(output_layout, NULL, &sgeom);

	wlr_scene_node_set_position(&root_bg->node, sgeom.x, sgeom.y);
	wlr_scene_rect_set_size(root_bg, sgeom.width, sgeom.height);

	/* Make sure the clients are hidden when somewm is locked */
	wlr_scene_node_set_position(&locked_bg->node, sgeom.x, sgeom.y);
	wlr_scene_rect_set_size(locked_bg, sgeom.width, sgeom.height);

	wl_list_for_each(m, &mons, link) {
		if (!m->wlr_output->enabled)
			continue;
		config_head = wlr_output_configuration_head_v1_create(config, m->wlr_output);

		/* Get the effective monitor geometry to use for surfaces */
		wlr_output_layout_get_box(output_layout, m->wlr_output, &m->m);
		m->w = m->m;
		wlr_scene_output_set_position(m->scene_output, m->m.x, m->m.y);

		wlr_scene_node_set_position(&m->fullscreen_bg->node, m->m.x, m->m.y);
		wlr_scene_rect_set_size(m->fullscreen_bg, m->m.width, m->m.height);

		if (m->lock_surface) {
			struct wlr_scene_tree *scene_tree = surface_scene_tree_from_data(m->lock_surface->surface);
			wlr_scene_node_set_position(&scene_tree->node, m->m.x, m->m.y);
			wlr_session_lock_surface_v1_configure(m->lock_surface, m->m.width, m->m.height);
		}

		/* Calculate the effective monitor geometry to use for clients */
		arrangelayers(m);
		/* Update screen object geometry and emit property:: signals if changed */
		{
			screen_t *screen = luaA_screen_get_by_monitor(globalconf_L, m);
			if (!screen && globalconf_L) {
				/* Re-enabled monitor has no screen (removed during disable).
				 * Create a fresh one — treated like a hotplug. */
				Monitor *tmp;
				int screen_index = 1;
				wl_list_for_each(tmp, &mons, link) {
					if (tmp != m && luaA_screen_get_by_monitor(globalconf_L, tmp))
						screen_index++;
				}
				screen = luaA_screen_new(globalconf_L, m, screen_index);
				if (screen) {
					lua_pop(globalconf_L, 1);
					m->needs_screen_added = 1;
				}
			}
			if (screen) {
				if (m->needs_screen_added) {
					/* New screen: cache geometry silently.
					 * Don't emit property::geometry before _added —
					 * Lua handlers (naughty) expect init_screen() to
					 * have run first. screen_added() fires in the
					 * add loop below and sets workarea = geometry. */
					some_monitor_get_geometry(m, &screen->geometry);
					screen->workarea = screen->geometry;
				} else {
					luaA_screen_update_geometry(globalconf_L, screen);
				}
			}
		}
		/* Don't move clients to the left output when plugging monitors */
		arrange(m);
		/* make sure fullscreen clients have the right size */
		if ((c = focustop(m)) && c->fullscreen)
			resize(c, m->m, 0);

		/* Try to re-set the gamma LUT when updating monitors,
		 * it's only really needed when enabling a disabled output, but meh. */
		m->gamma_lut_changed = 1;

		config_head->state.x = m->m.x;
		config_head->state.y = m->m.y;

		wlr_log(WLR_ERROR, "[HOTPLUG] updatemons geom: %s %d,%d %dx%d",
			m->wlr_output->name, m->m.x, m->m.y, m->m.width, m->m.height);

		if (!selmon) {
			selmon = m;
		}
	}

	/* Emit screen_added for newly hotplugged monitors.
	 * Done AFTER geometry loop (m->m is set), BEFORE orphaned clients
	 * are assigned, so Lua tags and wibar exist when clients arrive.
	 * Separate loop from geometry to avoid reentrancy issues —
	 * screen_added triggers Lua callbacks that may cause layout changes.
	 * in_updatemons=1 prevents recursive updatemons calls. */
	wl_list_for_each(m, &mons, link) {
		if (!m->needs_screen_added || !m->wlr_output->enabled)
			continue;
		m->needs_screen_added = 0;

		screen_t *screen = luaA_screen_get_by_monitor(globalconf_L, m);
		if (screen && screen->valid) {
			wlr_log(WLR_ERROR, "[HOTPLUG] updatemons screen_added: %s",
				m->wlr_output->name);

			screen_t *old_primary = luaA_screen_get_primary_screen(globalconf_L);
			screen_added(globalconf_L, screen);
			luaA_screen_emit_list(globalconf_L);
			luaA_screen_emit_viewports(globalconf_L);

			screen_t *new_primary = luaA_screen_get_primary_screen(globalconf_L);
			if (new_primary == screen && old_primary != screen)
				luaA_screen_emit_primary_changed(globalconf_L, screen);

			/* Emit property::screen on the output (nil→screen) */
			if (m->output) {
				luaA_object_push(globalconf_L, m->output);
				luaA_object_emit_signal(globalconf_L, -1, "property::screen", 0);
				lua_pop(globalconf_L, 1);
			}

			banning_refresh();
			some_refresh();
		}
	}

	/* Emit deferred output "added" signals. Done AFTER screen_added so that
	 * o.screen is available in "added" handlers. */
	wl_list_for_each(m, &mons, link) {
		if (!m->needs_output_added)
			continue;
		m->needs_output_added = 0;
		if (m->output && globalconf_L) {
			luaA_object_push(globalconf_L, m->output);
			luaA_class_emit_signal(globalconf_L, &output_class, "added", 1);
		}
	}

	if (selmon && selmon->wlr_output->enabled) {
		struct wlr_surface *surf;
		foreach(client, globalconf.clients) {
			c = *client;
			if (!c->mon && (surf = client_surface(c)) && surf->mapped) {
				wlr_log(WLR_ERROR, "[HOTPLUG] updatemons orphan: %s → %s",
					client_get_title(c) ? client_get_title(c) : "?",
					selmon->wlr_output->name);
				setmon(c, selmon, 0);
			}
		}
		focus_restore(selmon);
		if (selmon->lock_surface) {
			client_notify_enter(selmon->lock_surface->surface,
					wlr_seat_get_keyboard(seat));
			client_activate_surface(selmon->lock_surface->surface, 1);
		}
	}

	wlr_log(WLR_ERROR, "[HOTPLUG] updatemons exit selmon=%s",
		selmon ? selmon->wlr_output->name : "NULL");

	/* FIXME: figure out why the cursor image is at 0,0 after turning all
	 * the monitors on.
	 * Move the cursor image where it used to be. It does not generate a
	 * wl_pointer.motion event for the clients, it's only the image what it's
	 * at the wrong position after all. */
	wlr_cursor_move(cursor, NULL, 0, 0);

	in_updatemons = 0;
	wlr_output_manager_v1_set_configuration(output_mgr, config);
	in_updatemons = 0;

	if (updatemons_pending) {
		updatemons_pending = 0;
		updatemons(NULL, NULL);
	}
}

void
updatetitle(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, set_title);
	lua_State *L;

	/* Guard against stale XWayland client after client_unmanage() */
	if (c->client_type == X11 && c->window == XCB_NONE)
		return;

	/* Use new property system for both Wayland and XWayland clients
	 * Both call client_set_name() which emits property::name signal */
	if (c->client_type == XDGShell) {
		property_handle_toplevel_title(listener, data);
	} else {
		/* XWayland: extract title from xwayland surface */
		L = globalconf_get_lua_State();
		luaA_object_push(L, c);
		client_set_name(L, -1, c->surface.xwayland->title
			? strdup(c->surface.xwayland->title) : NULL);
		lua_pop(L, 1);
	}

	if (c == focustop(c->mon))
		printstatus();

	if (c->toplevel_handle) {
		const char *title = client_get_title(c);
		if (title)
			wlr_foreign_toplevel_handle_v1_set_title(c->toplevel_handle, title);
	}
}

/* Cancel all pending activation token timeouts.
 * Called before hot-reload GLib source sweep to prevent compositor-owned
 * timeout sources from being destroyed by the ID-based scan. */
void
activation_tokens_cancel_all(void)
{
	for (size_t i = 0; i < pending_tokens_len; i++) {
		g_source_remove(pending_tokens[i].timeout_id);
		free(pending_tokens[i].token);
		free(pending_tokens[i].app_id);
	}
	pending_tokens_len = 0;
}

static gboolean
activation_token_timeout(gpointer user_data)
{
	char *token;
	size_t i;

	token = (char *)user_data;

	/* Find and remove the token */
	for (i = 0; i < pending_tokens_len; i++) {
		if (strcmp(pending_tokens[i].token, token) == 0) {
			/* Emit spawn::timeout signal (matches AwesomeWM spawn.c:115) */
			luaA_emit_signal_global_with_table("spawn::timeout", 2,
				"id", token);
			free(pending_tokens[i].token);
			free(pending_tokens[i].app_id);

			/* Shift remaining tokens */
			memmove(&pending_tokens[i], &pending_tokens[i + 1],
				(pending_tokens_len - i - 1) * sizeof(activation_token_t));
			pending_tokens_len--;
			break;
		}
	}

	free(token);
	return G_SOURCE_REMOVE;  /* One-shot timer */
}

/* Create activation token and store it */
char *activation_token_create(const char *app_id)
{
	struct wlr_xdg_activation_token_v1 *token;
	const char *token_name;
	size_t new_cap;
	activation_token_t *new_tokens;
	activation_token_t *slot;

	if (!activation)
		return NULL;

	token = wlr_xdg_activation_token_v1_create(activation);
	if (!token)
		return NULL;

	/* Commit the token to get the token string */
	token_name = wlr_xdg_activation_token_v1_get_name(token);
	if (!token_name)
		return NULL;

	/* Grow array if needed */
	if (pending_tokens_len >= pending_tokens_cap) {
		new_cap = pending_tokens_cap == 0 ? 8 : pending_tokens_cap * 2;
		new_tokens = realloc(pending_tokens, new_cap * sizeof(activation_token_t));
		if (!new_tokens)
			return NULL;
		pending_tokens = new_tokens;
		pending_tokens_cap = new_cap;
	}

	/* Store token with metadata */
	slot = &pending_tokens[pending_tokens_len++];
	slot->token = strdup(token_name);
	slot->app_id = app_id ? strdup(app_id) : NULL;

	/* Setup 20-second timeout (matches AwesomeWM) */
	slot->timeout_id = g_timeout_add_seconds(20, activation_token_timeout,
		strdup(token_name));


	return slot->token;
}

/* Cleanup token (called from urgent handler on match) */
void activation_token_cleanup(const char *token)
{
	size_t i;

	if (!token)
		return;

	for (i = 0; i < pending_tokens_len; i++) {
		if (strcmp(pending_tokens[i].token, token) == 0) {
			/* Cancel timeout */
			g_source_remove(pending_tokens[i].timeout_id);


			free(pending_tokens[i].token);
			free(pending_tokens[i].app_id);

			/* Shift remaining tokens */
			memmove(&pending_tokens[i], &pending_tokens[i + 1],
				(pending_tokens_len - i - 1) * sizeof(activation_token_t));
			pending_tokens_len--;
			return;
		}
	}
}
void urgent(struct wl_listener *listener, void *data)
{
	struct wlr_xdg_activation_v1_request_activate_event *event;
	Client *c;
	const char *token_name;
	bool token_matched;
	lua_State *L;

	event = data;
	c = NULL;
	token_matched = false;

	toplevel_from_wlr_surface(event->surface, &c, NULL);
	if (!c)
		return;

	/* Extract token from activation event */
	token_name = event->token ? wlr_xdg_activation_token_v1_get_name(event->token) : NULL;

	/* Validate token against pending tokens */
	if (token_name) {
		size_t i;
		for (i = 0; i < pending_tokens_len; i++) {
			if (strcmp(pending_tokens[i].token, token_name) == 0) {
				token_matched = true;

				/* Set startup_id on client (matches AwesomeWM pattern) */
				if (c->startup_id)
					free(c->startup_id);
				c->startup_id = strdup(token_name);

				/* Clean up matched token */
				activation_token_cleanup(token_name);

				/* Emit spawn::completed signal (matches AwesomeWM spawn.c:167) */
				luaA_emit_signal_global_with_table("spawn::completed", 2,
					"id", token_name);
				break;
			}
		}
	}

	/* Emit request::activate signal to Lua (matches AwesomeWM) */
	L = globalconf_get_lua_State();
	luaA_object_push(L, c);
	lua_pushstring(L, token_matched ? "startup" : "client");  /* context */
	luaA_object_emit_signal(L, -2, "request::activate", 1);
	lua_pop(L, 1);

	/* Emit request::urgent and let Lua decide (matches AwesomeWM) */
	luaA_object_push(L, c);
	lua_pushboolean(L, true);
	luaA_object_emit_signal(L, -2, "request::urgent", 1);
	lua_pop(L, 1);
}

void
virtualkeyboard(struct wl_listener *listener, void *data)
{
	struct wlr_virtual_keyboard_v1 *kb = data;
	/* virtual keyboards shouldn't share keyboard group */
	KeyboardGroup *group = createkeyboardgroup();
	/* Set the keymap to match the group keymap */
	wlr_keyboard_set_keymap(&kb->keyboard, group->wlr_group->keyboard.keymap);
	LISTEN(&kb->keyboard.base.events.destroy, &group->destroy, destroykeyboardgroup);

	/* Add the new keyboard to the group */
	wlr_keyboard_group_add_keyboard(group->wlr_group, &kb->keyboard);
}

void
virtualpointer(struct wl_listener *listener, void *data)
{
	struct wlr_virtual_pointer_v1_new_pointer_event *event = data;
	struct wlr_input_device *device = &event->new_pointer->pointer.base;

	wlr_cursor_attach_input_device(cursor, device);
	if (event->suggested_output)
		wlr_cursor_map_input_to_output(cursor, device, event->suggested_output);
}

Monitor *
xytomon(double x, double y)
{
	struct wlr_output *o = wlr_output_layout_output_at(output_layout, x, y);
	return o ? o->data : NULL;
}

/** Check if a drawin accepts input at a given point (relative to drawin).
 * Returns true if input should be accepted, false if it should pass through.
 * Used for implementing click-through regions via shape_input and shape_bounding.
 *
 * In X11/AwesomeWM, shape_bounding affects both visual AND input regions.
 * shape_input takes precedence if set; otherwise shape_bounding is used.
 */
static bool
drawin_accepts_input_at(drawin_t *d, double local_x, double local_y)
{
	cairo_surface_t *shape;
	int width, height;
	unsigned char *data;
	int stride;
	int px, py;
	int byte_offset, bit_offset;

	if (!d)
		return true;

	/* shape_input takes precedence over shape_bounding */
	shape = d->shape_input;

	/* If no shape_input, fall back to shape_bounding (X11 compatibility) */
	if (!shape)
		shape = d->shape_bounding;

	/* No shape = accept all input */
	if (!shape)
		return true;

	/* Verify surface is valid before accessing (fixes issue #197) */
	if (cairo_surface_status(shape) != CAIRO_STATUS_SUCCESS)
		return true;

	/* Get shape dimensions */
	width = cairo_image_surface_get_width(shape);
	height = cairo_image_surface_get_height(shape);

	/* 0x0 surface means pass through ALL input (AwesomeWM convention) */
	if (width == 0 || height == 0)
		return false;

	/* Convert coordinates to integers */
	px = (int)local_x;
	py = (int)local_y;

	/* Bounds check - outside shape = don't accept */
	if (px < 0 || py < 0 || px >= width || py >= height)
		return false;

	/* Get pixel data (A1 format: 1 bit per pixel, packed) */
	cairo_surface_flush(shape);
	data = cairo_image_surface_get_data(shape);
	stride = cairo_image_surface_get_stride(shape);

	/* A1 format: pixels packed 8 per byte, LSB first */
	byte_offset = (py * stride) + (px / 8);
	bit_offset = px % 8;

	return (data[byte_offset] >> bit_offset) & 1;
}

/* WAYLAND-DEVIATION: pdrawable parameter for titlebar hit-testing
 * AwesomeWM: Uses client_get_drawable_offset() to iterate titlebar geometries
 * after receiving a frame_window event (objects/client.c:3501).
 * somewm: The wlroots scene graph already knows which node is at (x,y), so we
 * extract the drawable directly from node->data during the scene walk. This
 * achieves the same result (titlebar clicks emit signals on the drawable) but
 * uses scene graph spatial queries instead of post-hoc geometry iteration.
 */
void
xytonode(double x, double y, struct wlr_surface **psurface,
		Client **pc, LayerSurface **pl, drawin_t **pd, drawable_t **pdrawable, double *nx, double *ny)
{
	struct wlr_scene_node *node, *pnode;
	struct wlr_surface *surface = NULL;
	Client *c = NULL;
	LayerSurface *l = NULL;
	drawin_t *d = NULL;
	drawable_t *titlebar_drawable = NULL;
	int layer;

	/* Safety check: scene must be initialized */
	if (!scene) {
		if (psurface) *psurface = NULL;
		if (pc) *pc = NULL;
		if (pl) *pl = NULL;
		if (pd) *pd = NULL;
		if (pdrawable) *pdrawable = NULL;
		return;
	}

	for (layer = NUM_LAYERS - 1; !surface && layer >= 0; layer--) {
		/* Safety check: layer tree must exist */
		if (!layers[layer])
			continue;
		if (!(node = wlr_scene_node_at(&layers[layer]->node, x, y, nx, ny)))
			continue;


		if (node->type == WLR_SCENE_NODE_BUFFER) {
			struct wlr_scene_buffer *buffer = wlr_scene_buffer_from_node(node);
			struct wlr_scene_surface *scene_surface = wlr_scene_surface_try_from_buffer(buffer);


			if (scene_surface) {
				surface = scene_surface->surface;
			} else {
				/* Check if this buffer belongs to a drawin or titlebar */

				/* A drawin's border buffer stores the drawin; its
				 * content buffer stores the drawable. */
				if (is_drawin_valid(node->data)) {
					drawin_t *candidate = node->data;
					if (drawin_accepts_input_at(candidate, x - candidate->x, y - candidate->y)) {
						d = candidate;
						goto found;
					}
				} else if (node->data) {
					drawable_t *drawable = (drawable_t *)node->data;

					if (drawable->owner_type == DRAWABLE_OWNER_DRAWIN) {
						/* This is a drawin's drawable */
						drawin_t *candidate = drawable->owner.drawin;
						/* Check shape_input to see if input passes through */
						if (drawin_accepts_input_at(candidate, x - candidate->x, y - candidate->y)) {
							d = candidate;
							/* For drawins, we found what we need - skip client check */
							goto found;
						}
						/* Input passes through this drawin, continue searching */
					} else if (drawable->owner_type == DRAWABLE_OWNER_CLIENT) {
						/* This is a titlebar drawable - store it and set client
						 * Matches AwesomeWM event.c:76-77 client_get_drawable_offset() */
						c = drawable->owner.client;
						titlebar_drawable = drawable;
						/* Continue to found label with client and titlebar_drawable set */
					}
				}
			}
		} else {
			/* Skip parent walk for non-buffer nodes (e.g., scene rects) -
			 * these are background elements that shouldn't intercept input */
			continue;
		}
		/* Walk the tree to find a node that knows the client */
		for (pnode = node; pnode && !c && !d; ) {
			/* Check if this node has a drawin */
			if (layer == LyrWibox && is_drawin_valid(pnode->data)) {
				drawin_t *candidate = (drawin_t *)pnode->data;
				/* Check shape_input to see if input passes through */
				if (drawin_accepts_input_at(candidate, x - candidate->x, y - candidate->y)) {
					d = candidate;
					break;
				}
				/* Input passes through, continue searching to parent (don't set c) */
			} else {
				/* Not a drawin - could be a client */
				c = pnode->data;
			}
			/* Safely traverse to parent - stop if we reach root */
			if (!pnode->parent)
				break;
			pnode = &pnode->parent->node;
		}
		/* pnode->data is whatever that node's owner stored: a live
		 * client, a live layer surface, or a pointer whose owner is
		 * gone. Decide which by membership, never by reading a
		 * discriminator through the pointer itself. */
		if (c && !is_client_valid(c)) {
			l = is_layersurface_valid(c) ? (LayerSurface *)c : NULL;
			c = NULL;
		}
	}

found:
	/* Validate client pointer - ensure it's still in globalconf.clients
	 * to avoid returning stale pointers from scene graph data fields */
	if (c && pc)
		if (!is_client_valid(c))
			c = NULL;  /* Stale pointer - don't return it */

	if (psurface) *psurface = surface;
	if (pc) *pc = c;
	if (pl) *pl = l;
	if (pd) *pd = d;
	if (pdrawable) *pdrawable = titlebar_drawable;
}

void
zoom(const Arg *arg)
{
	Client *c, *sel = focustop(selmon);
	int found_idx = -1;
	int i;

	if (!sel || !selmon || some_client_get_floating(sel))
		return;

	/* Search for the first tiled window that is not sel, marking sel as
	 * NULL if we pass it along the way */
	for (i = 0; i < globalconf.clients.len; i++) {
		c = globalconf.clients.tab[i];
		if (client_on_selected_tags(c) && !some_client_get_floating(c)) {
			if (c != sel) {
				found_idx = i;
				break;
			}
			sel = NULL;
		}
	}

	/* Return if no other tiled window was found */
	if (found_idx == -1)
		return;

	/* If we passed sel, move c to the front; otherwise, move sel to the
	 * front */
	if (!sel)
		sel = c;

	/* Remove sel from array and push to front */
	sync_tiling_reorder(sel);

	focusclient(sel, 1);
	arrange(selmon);
}

#ifdef XWAYLAND
void
activatex11(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, activate);

	/* Only "managed" windows can be activated */
	if (client_is_unmanaged(c))
		return;

	/* Guard against stale client: after client_unmanage() invalidates the
	 * client (window = XCB_NONE), this listener may still fire if the
	 * XWayland surface hasn't been destroyed yet (e.g., Discord close-to-tray
	 * then re-launch). Skip to prevent use-after-free and Lua panics. */
	if (c->window == XCB_NONE)
		return;

	/* Tell XWayland the surface is activated at the X11 level */
	wlr_xwayland_surface_activate(c->surface.xwayland, 1);

	/* Emit request::activate signal to Lua so it can grant keyboard focus.
	 * This matches the pattern used by foreign_toplevel_request_activate()
	 * and ensures XWayland clients go through the same focus permission
	 * system as native Wayland clients. */
	lua_State *L = globalconf_get_lua_State();
	luaA_object_push(L, c);
	lua_pushstring(L, "xwayland");  /* context */
	lua_newtable(L);  /* hints table */
	lua_pushboolean(L, true);
	lua_setfield(L, -2, "raise");
	luaA_object_emit_signal(L, -3, "request::activate", 2);
	lua_pop(L, 1);
}

void
associatex11(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, associate);
	struct wlr_surface *surface = client_surface(c);

	if (!surface) {
		return;
	}

	LISTEN(&surface->events.map, &c->map, mapnotify);
	LISTEN(&surface->events.unmap, &c->unmap, unmapnotify);
}

void
configurex11(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, configure);
	struct wlr_xwayland_surface_configure_event *event = data;
	if (c->window == XCB_NONE)
		return;
	if (!client_surface(c) || !client_surface(c)->mapped) {
		wlr_xwayland_surface_configure(c->surface.xwayland,
				event->x, event->y, event->width, event->height);
		return;
	}
	if (client_is_unmanaged(c)) {
		wlr_scene_node_set_position(&c->scene->node, event->x, event->y);
		wlr_xwayland_surface_configure(c->surface.xwayland,
				event->x, event->y, event->width, event->height);
		return;
	}
	if (some_client_get_floating(c)) {
		resize(c, (struct wlr_box){.x = event->x - c->bw,
				.y = event->y - c->bw, .width = event->width,
				.height = event->height}, 0);
	} else {
		arrange(c->mon);
	}
}

void
createnotifyx11(struct wl_listener *listener, void *data)
{
	/* XWayland client creation - follows same pattern as createnotify()
	 * but adapts for XWayland-specific protocols */
	struct wlr_xwayland_surface *xsurface = data;
	Client *c;
	lua_State *L;

	L = globalconf_get_lua_State();

	/* Create Lua client object (matches AwesomeWM client_manage line 2138) */
	c = client_new(L);
	/* client_new() leaves the client on the Lua stack at index -1 */

	/* Assign unique client ID (Sway-style incrementing counter) */
	c->id = next_client_id++;

	/* Link to XWayland surface (adapts X11 window linkage to XWayland) */
	xsurface->data = c;
	c->surface.xwayland = xsurface;
	c->client_type = X11;
	/* Set the window ID for EWMH/X11 property lookups */
	c->window = xsurface->window_id;
	c->bw = client_is_unmanaged(c) ? 0 : get_border_width();

	/* NOTE: Do NOT call ewmh_client_check_hints() here!
	 * At this point the XWayland surface exists but may not be fully initialized.
	 * Making XCB property queries here can interfere with the XWayland protocol.
	 * EWMH hints will be read in mapnotify() when the surface is ready. */

	/* Register XWayland event listeners */
	LISTEN(&xsurface->events.associate, &c->associate, associatex11);
	LISTEN(&xsurface->events.destroy, &c->destroy, destroynotify);
	LISTEN(&xsurface->events.dissociate, &c->dissociate, dissociatex11);
	LISTEN(&xsurface->events.request_activate, &c->activate, activatex11);
	LISTEN(&xsurface->events.request_configure, &c->configure, configurex11);
	LISTEN(&xsurface->events.request_fullscreen, &c->request_fullscreen, fullscreennotify);
	LISTEN(&xsurface->events.set_hints, &c->set_hints, sethints);
	LISTEN(&xsurface->events.set_title, &c->set_title, updatetitle);

	/* Add to global clients array (matches AwesomeWM client_manage line 2202) */
	lua_pushvalue(L, -1);
	client_array_push(&globalconf.clients, luaA_object_ref(L, -1));

	/* Add to stack (matches AwesomeWM client_manage) */
	stack_client_push(c);

	/* Emit client::list signal (matches AwesomeWM line 2266) */
	luaA_class_emit_signal(L, &client_class, "list", 0);

	/* Pop the client from the Lua stack */
	lua_pop(L, 1);
}

void
dissociatex11(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, dissociate);
	wl_list_remove(&c->map.link);
	wl_list_remove(&c->unmap.link);
	c->map.link.next = c->map.link.prev = NULL;
	c->unmap.link.next = c->unmap.link.prev = NULL;
}

void
sethints(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, set_hints);
	xcb_icccm_wm_hints_t *hints = c->surface.xwayland->hints;
	lua_State *L;

	if (!hints)
		return;

	if (c->window == XCB_NONE)
		return;

	/* Get Lua state for signal emission */
	L = globalconf_get_lua_State();
	luaA_object_push(L, c);

	/* Emit request::urgent and let Lua decide (matches AwesomeWM property.c:203-204) */
	lua_pushboolean(L, xcb_icccm_wm_hints_get_urgency(hints));
	luaA_object_emit_signal(L, -2, "request::urgent", 1);

	/* Handle input focus hint (XCB_ICCCM_WM_HINT_INPUT)
	 * If input hint is set and false, client should not receive focus */
	if (hints->flags & XCB_ICCCM_WM_HINT_INPUT)
		c->nofocus = !hints->input;

	/* Handle window group (XCB_ICCCM_WM_HINT_WINDOW_GROUP) */
	if (hints->flags & XCB_ICCCM_WM_HINT_WINDOW_GROUP)
		client_set_group_window(L, -1, hints->window_group);

	/* TODO: Handle icon pixmaps (only if no EWMH icon already set)
	 * XCB_ICCCM_WM_HINT_ICON_PIXMAP and optionally XCB_ICCCM_WM_HINT_ICON_MASK
	 * Requires client_set_icon_from_pixmaps() to be properly declared and tested.
	 * Most modern apps use EWMH icons (_NET_WM_ICON) instead of WM_HINTS pixmaps. */

	lua_pop(L, 1);
	printstatus();
}

void
xwaylandready(struct wl_listener *listener, void *data)
{
	struct wlr_xcursor *xcursor;
	xcb_connection_t *conn;
	const xcb_setup_t *setup;
	xcb_screen_iterator_t iter;

	/* assign the one and only seat */
	wlr_xwayland_set_seat(xwayland, seat);

	/* Set the default XWayland cursor to match the rest of somewm. */
	if ((xcursor = wlr_xcursor_manager_get_xcursor(cursor_mgr, "default", 1)))
		COMPAT_XWAYLAND_SET_CURSOR(xwayland, xcursor->images[0]);

	/* Initialize XCB connection for EWMH support (AwesomeWM pattern) */
	conn = xcb_connect(xwayland->display_name, NULL);
	if (xcb_connection_has_error(conn)) {
		fprintf(stderr, "somewm: Failed to connect to XWayland display %s\n",
		        xwayland->display_name);
		return;
	}
	globalconf.connection = conn;

	/* Set up X11 screen structure for EWMH (AwesomeWM pattern) */
	setup = xcb_get_setup(conn);
	iter = xcb_setup_roots_iterator(setup);
	if (!iter.rem) {
		fprintf(stderr, "somewm: XWayland setup has no screens\n");
		return;
	}

	/* Allocate and populate screen structure */
	globalconf.screen = calloc(1, sizeof(*globalconf.screen));
	if (!globalconf.screen) {
		fprintf(stderr, "somewm: Failed to allocate screen structure\n");
		return;
	}
	globalconf.screen->root = iter.data->root;
	globalconf.screen->black_pixel = iter.data->black_pixel;
	globalconf.screen->root_depth = iter.data->root_depth;
	globalconf.screen->root_visual = iter.data->root_visual;

	/* Initialize EWMH atoms (must be done before ewmh_init) */
	init_ewmh_atoms(conn);

	/* Initialize EWMH support on root window */
	ewmh_init(conn, 0);

	/* Connect Lua signals for automatic EWMH property updates */
	ewmh_init_lua();

	log_info("EWMH support initialized for XWayland");

	/* Notify Lua that XWayland is fully usable: DISPLAY socket bound,
	 * EWMH atoms initialized, Lua property handlers connected. Subscribers
	 * (e.g. autostart of Qt5/GTK X11 apps that race the DISPLAY socket)
	 * can act now. The flag lets luaA_hot_reload() re-emit for late
	 * subscribers after rc.lua reload. */
	globalconf.xwayland_ready_seen = true;
	luaA_emit_signal_global("xwayland::ready");
}
#endif

/* Search paths for Lua modules - set via -L/--search flag */
#define MAX_SEARCH_PATHS 16
static const char *search_paths[MAX_SEARCH_PATHS];
static int num_search_paths = 0;

/* Declared in luaa.c */
void luaA_add_search_paths(const char **paths, int count);
void luaA_set_confpath(const char *path);

/* Get distro name from /etc/os-release */
static const char *
get_distro_name(void)
{
	static char distro[256] = "unknown";
	char line[256];
	FILE *f;

	f = fopen("/etc/os-release", "r");
	if (!f)
		return distro;

	while (fgets(line, sizeof(line), f)) {
		if (strncmp(line, "PRETTY_NAME=", 12) == 0) {
			char *start = line + 12;
			size_t len;
			/* Strip leading quote */
			if (*start == '"') start++;
			len = strlen(start);
			/* Strip trailing newline and quote */
			while (len > 0 && (start[len-1] == '\n' || start[len-1] == '"'))
				start[--len] = '\0';
			snprintf(distro, sizeof(distro), "%s", start);
			break;
		}
	}
	fclose(f);
	return distro;
}

/* Get GPU info from /sys/class/drm */
static const char *
get_gpu_info(void)
{
	static char gpu[256] = "unknown";
	char path[64];
	char line[128];
	char driver[64] = "";
	char pci_id[32] = "";
	FILE *f;
	int i;

	/* Try card0, card1, etc. */
	for (i = 0; i < 4; i++) {
		snprintf(path, sizeof(path), "/sys/class/drm/card%d/device/uevent", i);
		f = fopen(path, "r");
		if (!f)
			continue;

		while (fgets(line, sizeof(line), f)) {
			if (strncmp(line, "DRIVER=", 7) == 0) {
				char *start = line + 7;
				size_t len = strlen(start);
				if (len > 0 && start[len-1] == '\n')
					start[len-1] = '\0';
				snprintf(driver, sizeof(driver), "%s", start);
			} else if (strncmp(line, "PCI_ID=", 7) == 0) {
				char *start = line + 7;
				size_t len = strlen(start);
				if (len > 0 && start[len-1] == '\n')
					start[len-1] = '\0';
				snprintf(pci_id, sizeof(pci_id), "%s", start);
			}
		}
		fclose(f);

		if (driver[0]) {
			snprintf(gpu, sizeof(gpu), "%s%s%s%s", driver,
				pci_id[0] ? " (" : "", pci_id,
				pci_id[0] ? ")" : "");
			break;
		}
	}
	return gpu;
}

/* Get Lua runtime version string */
static const char *
get_lua_runtime_version(lua_State *L)
{
	static char version[128];

	/* Check for LuaJIT first */
	lua_getglobal(L, "jit");
	if (lua_istable(L, -1)) {
		lua_getfield(L, -1, "version");
		if (lua_isstring(L, -1)) {
			snprintf(version, sizeof(version), "%s", lua_tostring(L, -1));
			lua_pop(L, 2);
			return version;
		}
		lua_pop(L, 1);
	}
	lua_pop(L, 1);

	/* Fall back to standard Lua _VERSION */
	lua_getglobal(L, "_VERSION");
	if (lua_isstring(L, -1)) {
		snprintf(version, sizeof(version), "%s", lua_tostring(L, -1));
	} else {
		snprintf(version, sizeof(version), "unknown");
	}
	lua_pop(L, 1);
	return version;
}

/* Get LGI version */
static const char *
get_lgi_version(lua_State *L)
{
#ifdef LGI_VERSION
	/* Use compile-time detected version */
	(void)L;
	return LGI_VERSION;
#else
	/* Fallback to runtime detection */
	static char version[64] = "unknown";

	/* Try: require('lgi.version') */
	if (luaL_dostring(L, "return require('lgi.version')") == 0) {
		if (lua_isstring(L, -1)) {
			snprintf(version, sizeof(version), "%s", lua_tostring(L, -1));
		}
	}
	lua_pop(L, 1);
	return version;
#endif
}

/* Add search paths to a Lua state's package.path and package.cpath */
static void
add_search_paths_to_lua(lua_State *L, const char **paths, int count)
{
	const char *cur_path;

	for (int i = 0; i < count; i++) {
		const char *dir = paths[i];

		/* Add to package.path */
		lua_getglobal(L, "package");
		lua_getfield(L, -1, "path");
		cur_path = lua_tostring(L, -1);
		lua_pop(L, 1);
		lua_pushfstring(L, "%s/?.lua;%s/?/init.lua;%s", dir, dir, cur_path);
		lua_setfield(L, -2, "path");

		/* Add to package.cpath */
		lua_getfield(L, -1, "cpath");
		cur_path = lua_tostring(L, -1);
		lua_pop(L, 1);
		lua_pushfstring(L, "%s/?.so;%s", dir, cur_path);
		lua_setfield(L, -2, "cpath");

		lua_pop(L, 1); /* pop package table */
	}
}

/* Print comprehensive version info in markdown format */
static void
print_version_info(const char **paths, int num_paths)
{
	struct utsname uts;
	lua_State *L;
	const char *wayland_display, *xdg_session_type;
	int is_nested;

	/* Get kernel/arch info */
	if (uname(&uts) < 0) {
		strcpy(uts.sysname, "unknown");
		strcpy(uts.release, "unknown");
		strcpy(uts.machine, "unknown");
	}

	/* Create Lua state for version detection */
	L = luaL_newstate();
	luaL_openlibs(L);

	/* Apply any -L search paths so we can find lgi */
	if (num_paths > 0)
		add_search_paths_to_lua(L, paths, num_paths);

	/* Detect session environment */
	wayland_display = getenv("WAYLAND_DISPLAY");
	xdg_session_type = getenv("XDG_SESSION_TYPE");
	is_nested = (wayland_display != NULL);

	/* Print markdown-formatted version info */
	printf("## somewm version info\n\n");

	printf("**somewm:** %s (%s)\n", VERSION, COMMIT_DATE);
	printf("**wlroots:** %s\n", WLROOTS_VERSION);
	printf("**Lua:** %s (compiled: %s)\n", get_lua_runtime_version(L), LUA_RELEASE);
	printf("**LGI:** %s\n", get_lgi_version(L));

#ifdef WITH_DBUS
	printf("**Build:** D-Bus=yes");
#else
	printf("**Build:** D-Bus=no");
#endif
#ifdef XWAYLAND
	printf(", XWayland=yes\n");
#else
	printf(", XWayland=no\n");
#endif

	printf("\n**System:**\n");
	printf("- Distro: %s\n", get_distro_name());
	printf("- Kernel: %s\n", uts.release);
	printf("- Arch: %s\n", uts.machine);
	printf("- GPU: %s\n", get_gpu_info());
	printf("- Session: %s (nested: %s)\n",
		xdg_session_type ? xdg_session_type : "unknown",
		is_nested ? "yes" : "no");

	lua_close(L);
	exit(EXIT_SUCCESS);
}

/* ========================================================================
 * Test helpers — headless output hotplug simulation
 * ======================================================================== */

static struct wlr_backend *test_headless_backend;

static void
find_headless_cb(struct wlr_backend *b, void *data)
{
	if (wlr_backend_is_headless(b))
		*(struct wlr_backend **)data = b;
}

const char *
some_test_add_output(unsigned int width, unsigned int height)
{
	if (!test_headless_backend) {
		if (wlr_backend_is_headless(backend)) {
			test_headless_backend = backend;
		} else if (wlr_backend_is_multi(backend)) {
			/* Search for existing headless sub-backend */
			wlr_multi_for_each_backend(backend, find_headless_cb,
				&test_headless_backend);
			if (!test_headless_backend) {
				/* Create one and add it to the multi-backend */
				test_headless_backend =
					wlr_headless_backend_create(event_loop);
				if (!test_headless_backend)
					return NULL;
				wlr_multi_backend_add(backend,
					test_headless_backend);
				if (!wlr_backend_start(test_headless_backend))
					return NULL;
			}
		} else {
			return NULL;
		}
	}

	struct wlr_output *output =
		wlr_headless_add_output(test_headless_backend, width, height);
	if (!output)
		return NULL;

	return output->name;
}

int
some_test_remove_output(const char *name)
{
	Monitor *m;

	wl_list_for_each(m, &mons, link) {
		if (strcmp(m->wlr_output->name, name) != 0)
			continue;
		/* Headless outputs only: never destroy a real connector. */
		if (!wlr_output_is_headless(m->wlr_output))
			return 0;
		wlr_output_destroy(m->wlr_output);
		return 1;
	}
	return 0;
}

/** Find liblgi_closure_guard.so by searching multiple paths.
 * Returns a pointer to a static buffer containing the path, or NULL. */
static const char *
find_lgi_guard(void)
{
	static char found[PATH_MAX];
	const char *name = "/liblgi_closure_guard.so";

	/* 1. Relative to the running binary (handles any prefix).
	 * Before the compiled-in libdir, so a binary run out of a build
	 * directory uses the guard built beside it rather than whatever an
	 * older `make install` left in SOMEWM_LIBDIR. For an installed
	 * binary the two resolve to the same file. */
	char self[PATH_MAX];
	ssize_t len = readlink("/proc/self/exe", self, sizeof(self) - 1);
	if (len > 0) {
		self[len] = '\0';
		/* Strip binary name to get bindir, then try ../lib, ../lib64,
		 * and bindir itself (for running directly from build/) */
		char *slash = strrchr(self, '/');
		if (slash) {
			*slash = '\0';
			const char *suffixes[] = { "/../lib", "/../lib64", "" };
			for (size_t i = 0; i < 3; i++) {
				int n = snprintf(found, sizeof(found), "%s%s%s",
					self, suffixes[i], name);
				if (n > 0 && (size_t)n < sizeof(found)
				    && access(found, R_OK) == 0)
					return found;
			}
		}
	}

	/* 2. Compiled-in libdir */
	snprintf(found, sizeof(found), "%s%s", SOMEWM_LIBDIR, name);
	if (access(found, R_OK) == 0)
		return found;

	/* 3. Common system paths */
	const char *search[] = {
		"/usr/local/lib64", "/usr/local/lib",
		"/usr/lib64", "/usr/lib",
	};
	for (size_t i = 0; i < sizeof(search) / sizeof(search[0]); i++) {
		snprintf(found, sizeof(found), "%s%s", search[i], name);
		if (access(found, R_OK) == 0)
			return found;
	}

	return NULL;
}

/** Ensure the Lgi closure guard is loaded for safe hot-reload.
 * If the guard .so is installed but not yet preloaded, re-exec with
 * LD_PRELOAD so users never have to set it manually. */
static void
ensure_lgi_guard(int argc, char *argv[])
{
	/* Already loaded? */
	if (dlsym(RTLD_DEFAULT, "lgi_guard_bump_generation"))
		return;

	const char *guard_path = find_lgi_guard();
	if (!guard_path) {
		fprintf(stderr, "somewm: WARNING: liblgi_closure_guard.so not found, "
			"hot-reload may crash\n");
		return;
	}

	/* Prepend to LD_PRELOAD and re-exec */
	const char *existing = getenv("LD_PRELOAD");
	char buf[PATH_MAX + 256];
	if (existing && existing[0])
		snprintf(buf, sizeof(buf), "%s:%s", guard_path, existing);
	else
		snprintf(buf, sizeof(buf), "%s", guard_path);
	setenv("LD_PRELOAD", buf, 1);

	/* Suppress ASAN link-order complaint when guard is built without it */
	const char *asan_opts = getenv("ASAN_OPTIONS");
	if (asan_opts) {
		char asan_buf[4096];
		snprintf(asan_buf, sizeof(asan_buf), "%s:verify_asan_link_order=0", asan_opts);
		setenv("ASAN_OPTIONS", asan_buf, 1);
	} else {
		setenv("ASAN_OPTIONS", "verify_asan_link_order=0", 1);
	}

	execvp(argv[0], argv);
	/* If exec fails, continue without the guard */
}

/* lua_close() dlcloses every C module the package library loaded, but
 * GObject type registration is process-global and permanent, so
 * libgirepository cannot be unloaded and loaded again: the fresh state's
 * require("lgi") re-registers the GIRepository type, GLib refuses, and
 * gi_require crashes on the failed object. */
static int
pin_lgi_lib_cb(struct dl_phdr_info *info, size_t size, void *data)
{
	(void)size;
	(void)data;

	if (!info->dlpi_name || !info->dlpi_name[0])
		return 0;
	if (!strstr(info->dlpi_name, "corelgilua") &&
	    !strstr(info->dlpi_name, "libgirepository"))
		return 0;

	if (!dlopen(info->dlpi_name, RTLD_LAZY | RTLD_NOLOAD | RTLD_NODELETE))
		fprintf(stderr, "somewm: hot-reload: failed to pin %s: %s\n",
			info->dlpi_name, dlerror());
	return 0;
}

/** Promote lgi's C libraries to RTLD_NODELETE so closing the Lua state
 * leaves them resident and the next require("lgi") re-binds to the copy
 * whose GTypes are already registered. No-op if lgi was never loaded. */
void
somewm_pin_lgi_libs(void)
{
	dl_iterate_phdr(pin_lgi_lib_cb, NULL);
}

int
main(int argc, char *argv[])
{
	/* Line-buffer stdout so rc.lua print() output appears promptly even when
	 * stdout is redirected to a file or pipe (e.g. `somewm-client test`, tee,
	 * journald). Without this glibc block-buffers a non-TTY stdout and the
	 * output is never flushed while the compositor runs. stderr is unbuffered. */
	setvbuf(stdout, NULL, _IOLBF, 0);

	ensure_lgi_guard(argc, argv);
	unsetenv("LD_PRELOAD");  /* Guard is loaded; don't leak to children */

	/* string.wlen() uses mbstowcs(), which needs the environment's character
	 * locale. Leave numeric parsing and formatting in the C locale. */
	if (!setlocale(LC_CTYPE, ""))
		fprintf(stderr, "somewm: could not initialize character locale from environment\n");

	char *startup_cmd = NULL;
	char *check_config = NULL;
	int check_level = -1;  /* -1 = unset (default: warning) */
	int show_version = 0;
	int c;

	/* Store argv for restart capability (AwesomeWM API parity).
	 * Uses static storage in luaa.c so memset of globalconf can't clobber it. */
	luaA_set_argv(argv);

	const struct option long_options[] = {
		{"help",    no_argument,       0, 'h'},
		{"version", no_argument,       0, 'v'},
		{"verbose", no_argument,       0, 256},  /* info-level logging */
		{"debug",   no_argument,       0, 'd'},
		{"config",  required_argument, 0, 'c'},
		{"search",  required_argument, 0, 'L'},
		{"startup", required_argument, 0, 's'},
		{"check",       required_argument, 0, 'k'},
		{"check-level", required_argument, 0, 257},
		{0, 0, 0, 0}
	};

	while ((c = getopt_long(argc, argv, "c:s:L:hdvk:", long_options, NULL)) != -1) {
		switch (c) {
		case 'c':
			luaA_set_confpath(optarg);
			break;
		case 's':
			startup_cmd = optarg;
			break;
		case 'k':
			check_config = optarg;
			break;
		case 'L':
			if (num_search_paths < MAX_SEARCH_PATHS) {
				search_paths[num_search_paths++] = optarg;
			} else {
				fprintf(stderr, "Warning: too many search paths, ignoring %s\n", optarg);
			}
			break;
		case 'd':
			globalconf.log_level = 3;  /* WLR_DEBUG */
			break;
		case 256:  /* --verbose */
			globalconf.log_level = 2;  /* WLR_INFO */
			break;
		case 'v':
			show_version = 1;
			break;
		case 257:  /* --check-level */
			if (strcmp(optarg, "critical") == 0)
				check_level = 2;
			else if (strcmp(optarg, "warning") == 0)
				check_level = 1;
			else if (strcmp(optarg, "info") == 0)
				check_level = 0;
			else {
				fprintf(stderr, "Error: --check-level must be 'critical', 'warning', or 'info'\n");
				goto usage;
			}
			break;
		default:
			goto usage;
		}
	}
	if (optind < argc)
		goto usage;

	/* Show version after all args parsed so -L paths are available */
	if (show_version)
		print_version_info(search_paths, num_search_paths);

	/* Check mode: scan config for compatibility issues without starting compositor */
	if (check_config) {
		bool use_color = isatty(STDOUT_FILENO);
		int level = (check_level >= 0) ? check_level : 1;  /* default: warning */
		int result = luaA_check_config(check_config, use_color, level);
		return result;
	}

	/* Wayland requires XDG_RUNTIME_DIR for creating its communications socket */
	if (!getenv("XDG_RUNTIME_DIR"))
		die("XDG_RUNTIME_DIR must be set");

	/* Pass search paths to Lua init */
	if (num_search_paths > 0)
		luaA_add_search_paths(search_paths, num_search_paths);

	/* Store argc/argv in globalconf for hot-reload and debug logging */
	globalconf.argc = argc;
	globalconf.argv = argv;

	setup();
	run(startup_cmd);
	cleanup();
	return EXIT_SUCCESS;

usage:
	die("Usage: %s [-v] [-d] [--verbose] [-c config] [-L search_path] [-s startup_command] [-k config]\n"
	    "  -v, --version      Show version and diagnostic info\n"
	    "      --verbose      Enable info-level logging (more output)\n"
	    "  -d, --debug        Enable debug logging (maximum output)\n"
	    "  -c, --config FILE  Use specified config file (AwesomeWM compatible)\n"
	    "                     Pass NONE to skip user config and load the bundled default\n"
	    "  -L, --search DIR   Add directory to Lua module search path\n"
	    "  -s, --startup CMD  Run command after startup\n"
	    "  -k, --check CONFIG       Check config for Wayland compatibility issues\n"
	    "      --check-level LEVEL   Minimum severity for non-zero exit: critical, warning (default), info", argv[0]);
}
