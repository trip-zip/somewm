/* input.c - Input handling for somewm compositor */

#include "objects/ui_box.h"
#include <libinput.h>
#include <linux/input-event-codes.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <wayland-server-core.h>
#include <wlr/backend.h>
#include <wlr/backend/libinput.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_cursor_shape_v1.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_fractional_scale_v1.h>
#include <wlr/types/wlr_idle_notify_v1.h>
#include <wlr/types/wlr_input_device.h>
#include <wlr/types/wlr_keyboard.h>
#include <wlr/types/wlr_keyboard_group.h>
#include <wlr/types/wlr_keyboard_shortcuts_inhibit_v1.h>
#include <wlr/types/wlr_layer_shell_v1.h>
#include <wlr/types/wlr_pointer.h>
#include <wlr/types/wlr_pointer_constraints_v1.h>
#include <wlr/types/wlr_pointer_gestures_v1.h>
#include <wlr/types/wlr_primary_selection.h>
#include <wlr/types/wlr_relative_pointer_v1.h>
#include <wlr/types/wlr_seat.h>
#include <wlr/types/wlr_switch.h>
#include <wlr/types/wlr_tablet_pad.h>
#include <wlr/types/wlr_tablet_tool.h>
#include <wlr/types/wlr_tablet_v2.h>
#include <wlr/types/wlr_touch.h>
#include <wlr/types/wlr_xcursor_manager.h>
#include <wlr/util/log.h>
#include <wlr/util/region.h>
#include <xkbcommon/xkbcommon.h>

#include "somewm.h"
#include "somewm_api.h"
#include "input.h"
#include "event.h"
#include "event_queue.h"
#include "monitor.h"
#include "declare.h"
#include "globalconf.h"
#include "client.h"
#include "common/luaobject.h"
#include "common/util.h"
#include "objects/client.h"
#include "objects/drawin.h"
#include "objects/drawable.h"
#include "objects/keybinding.h"
#include "objects/keygrabber.h"
#include "objects/mousegrabber.h"
#include "objects/gesture.h"
#include "objects/layer_surface.h"
#include "objects/button.h"
#include "objects/root.h"
#include "objects/signal.h"
#include "event.h"
#include "xkb.h"
#include <wlr/types/wlr_virtual_keyboard_v1.h>
#include <wlr/types/wlr_virtual_pointer_v1.h>

/* macros */
#define CLEANMASK(mask) (mask & ~WLR_MODIFIER_CAPS & ~WLR_MODIFIER_MOD2)

#include "focus.h"
#include "window.h"
#include "somewm_internal.h"
#include "bench.h"

/* Module-private state */
static unsigned int cursor_mode;
static bool gesture_swipe_consumed = false;
static bool gesture_pinch_consumed = false;
static bool gesture_hold_consumed = false;
static struct wl_list keyboard_groups = {
	.prev = &keyboard_groups,
	.next = &keyboard_groups,
};

/* Forward declarations */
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
static void createswitch(struct wlr_switch *sw);
void gestureswipebegin(struct wl_listener *listener, void *data);
void gestureswipeupdate(struct wl_listener *listener, void *data);
void gestureswipeend(struct wl_listener *listener, void *data);
void gesturepinchbegin(struct wl_listener *listener, void *data);
void gesturepinchupdate(struct wl_listener *listener, void *data);
void gesturepinchend(struct wl_listener *listener, void *data);
void gestureholdbegin(struct wl_listener *listener, void *data);
void gestureholdend(struct wl_listener *listener, void *data);
static void destroytrackedpointer(struct wl_listener *listener, void *data);
static void destroytrackedtablet(struct wl_listener *listener, void *data);
static void destroytrackedtabletpad(struct wl_listener *listener, void *data);
static void destroytrackedtablettool(struct wl_listener *listener, void *data);
static void destroytrackedtouch(struct wl_listener *listener, void *data);
static void destroyswitchtracker(struct wl_listener *listener, void *data);
static void switchevent(struct wl_listener *listener, void *data);
static void createtablet(struct wlr_tablet *tablet);
static void createtabletpad(struct wlr_tablet_pad *pad);
static void createtouch(struct wlr_touch *touch);
static void apply_input_settings_to_device(struct wlr_input_device *base);
void mouse_emit_leave(lua_State *L);
void mouse_emit_client_enter(lua_State *L, client_t *c);
void mouse_emit_drawin_enter(lua_State *L, drawin_t *d);
void setpsel(struct wl_listener *listener, void *data);
void setsel(struct wl_listener *listener, void *data);
void requeststartdrag(struct wl_listener *listener, void *data);
void startdrag(struct wl_listener *listener, void *data);
void destroydrag(struct wl_listener *listener, void *data);
void destroydragicon(struct wl_listener *listener, void *data);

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

/* The tablet whose tool last moved the cursor, until a pointer moves or
 * clicks, or the tool leaves proximity. */
static TrackedTablet *cursor_tablet;

static bool
cursor_tablet_takes(struct wlr_surface *surface)
{
	return cursor_tablet && cursor_tablet->tablet_v2 && surface
		&& wlr_surface_accepts_tablet_v2(surface, cursor_tablet->tablet_v2);
}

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

static TrackedTablet *find_tracked_tablet_by_device(struct wlr_input_device *device);

typedef struct {
	struct wlr_switch *switch_dev;
	struct wl_listener toggle;
	struct wl_listener destroy;
} TrackedSwitch;

/* Listener structs */
struct wl_listener cursor_axis = {.notify = axisnotify};
struct wl_listener cursor_button = {.notify = buttonpress};
struct wl_listener cursor_frame = {.notify = cursorframe};
struct wl_listener cursor_motion = {.notify = motionrelative};
struct wl_listener cursor_motion_absolute = {.notify = motionabsolute};
struct wl_listener new_input_device = {.notify = inputdevice};
struct wl_listener new_virtual_keyboard = {.notify = virtualkeyboard};
struct wl_listener new_virtual_pointer = {.notify = virtualpointer};
struct wl_listener new_pointer_constraint = {.notify = createpointerconstraint};
struct wl_listener new_shortcuts_inhibitor = {.notify = createshortcutsinhibitor};
struct wl_listener gesture_swipe_begin = {.notify = gestureswipebegin};
struct wl_listener gesture_swipe_update = {.notify = gestureswipeupdate};
struct wl_listener gesture_swipe_end = {.notify = gestureswipeend};
struct wl_listener gesture_pinch_begin = {.notify = gesturepinchbegin};
struct wl_listener gesture_pinch_update = {.notify = gesturepinchupdate};
struct wl_listener gesture_pinch_end = {.notify = gesturepinchend};
struct wl_listener gesture_hold_begin = {.notify = gestureholdbegin};
struct wl_listener gesture_hold_end = {.notify = gestureholdend};
struct wl_listener request_cursor = {.notify = setcursor};
struct wl_listener request_set_psel = {.notify = setpsel};
struct wl_listener request_set_sel = {.notify = setsel};
struct wl_listener request_set_cursor_shape = {.notify = setcursorshape};
struct wl_listener request_start_drag = {.notify = requeststartdrag};
struct wl_listener start_drag = {.notify = startdrag};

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

	some_event_queue_global_with_table(SIG_SWITCH_TOGGLE, 6,
		"device_name", ts->switch_dev && ts->switch_dev->base.name
			? ts->switch_dev->base.name : "",
		"type", type,
		"state", event->switch_state == WLR_SWITCH_STATE_ON ? "on" : "off");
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

/* Who a pointer button belongs to. A press, a release and a scroll tick all
 * ask pointer_owner_at(), so they cannot disagree about a target. */
enum pointer_owner_kind {
	OWNER_NONE,     /* no bindings fire */
	OWNER_DESKTOP,  /* nothing under the pointer: root bindings */
	OWNER_DRAWIN,   /* a wibox: its signals and its buttons */
	OWNER_CLIENT,   /* a window or its titlebar: client signals and buttons */
	OWNER_FOREIGN,  /* a layer surface, or an X11 window that does not want
	                 * focus (a menu, a tooltip): no bindings */
};

struct pointer_owner {
	enum pointer_owner_kind kind;
	Client *c;              /* the client under the pointer, whatever the kind */
	drawable_t *titlebar;   /* the titlebar of c under the pointer, if any */
	drawin_t *drawin;
	LayerSurface *l;
	struct wlr_surface *surface;
	double sx, sy;
};

static struct pointer_owner
pointer_owner_at(double x, double y)
{
	struct declare_hit hit;
	struct pointer_owner o = {0};

	declare_hit_at(x, y, &hit);
	o.surface = hit.surface;
	o.sx = hit.sx;
	o.sy = hit.sy;
	switch (hit.kind) {
	case DECLARE_KIND_DRAWIN:
		o.kind = OWNER_DRAWIN;
		o.drawin = hit.object;
		break;
	case DECLARE_KIND_TITLEBAR:
		o.kind = OWNER_CLIENT;
		o.titlebar = hit.object;
		o.c = o.titlebar->owner.client;
		break;
	case DECLARE_KIND_CLIENT:
		o.c = hit.object;
		o.kind = !client_is_unmanaged(o.c) || client_wants_focus(o.c)
			? OWNER_CLIENT : OWNER_FOREIGN;
		break;
	case DECLARE_KIND_LAYER:
		o.kind = OWNER_FOREIGN;
		o.l = hit.object;
		break;
	default:
		/* No hit is the desktop. A kind with no case above has no
		 * bindings, so it must not fall to the root ones. */
		o.kind = hit.kind ? OWNER_FOREIGN : OWNER_DESKTOP;
		break;
	}
	return o;
}

/* Fire the owner's bindings for one button event at the cursor. Returns
 * whether a binding took the event. Only a wibox and the desktop can take
 * one: a window's bindings observe, and the app still gets the event. */
static bool
pointer_owner_button(const struct pointer_owner *o, uint32_t button, bool press)
{
	struct wlr_keyboard *keyboard = wlr_seat_get_keyboard(seat);
	uint32_t mods = CLEANMASK(keyboard ? wlr_keyboard_get_modifiers(keyboard) : 0);

	switch (o->kind) {
	case OWNER_DRAWIN:
		return luaA_drawin_button_check(o->drawin, (int)cursor->x - o->drawin->x,
			(int)cursor->y - o->drawin->y, button, mods, press);
	case OWNER_CLIENT: {
		int x = (int)cursor->x - o->c->geometry.x - client_border(o->c);
		int y = (int)cursor->y - o->c->geometry.y - client_border(o->c);

		/* The titlebar drawable first, then the client, as AwesomeWM's
		 * event_handle_button does. */
		if (o->titlebar)
			luaA_drawable_button_emit(o->c, o->titlebar, x, y, button, mods, press);
		luaA_client_button_check(o->c, x, y, button, mods, press);
		return false;
	}
	case OWNER_DESKTOP:
		return luaA_root_button_check(globalconf_get_lua_State(), button, mods,
			cursor->x, cursor->y, press) > 0;
	default:
		return false;
	}
}

/* The press of each held button, taken back at its release. The owner is
 * kept as its node handle, which stops resolving when the window or the
 * wibox is gone. */
static struct pointer_press {
	uint32_t button;
	enum pointer_owner_kind kind;
	uint64_t handle;
} pointer_presses[8];
static size_t pointer_presses_len;

/* Removes and returns a button's press. Its kind is OWNER_NONE when the
 * button has none. */
static struct pointer_press
pointer_press_take(uint32_t button)
{
	for (size_t i = 0; i < pointer_presses_len; i++) {
		if (pointer_presses[i].button != button)
			continue;
		struct pointer_press press = pointer_presses[i];
		pointer_presses[i] = pointer_presses[--pointer_presses_len];
		return press;
	}
	return (struct pointer_press) { 0 };
}

static void
pointer_press_store(uint32_t button, const struct pointer_owner *o)
{
	const struct node *n = o->kind == OWNER_DRAWIN ? o->drawin->node
		: o->kind == OWNER_CLIENT ? o->c->node : NULL;

	pointer_press_take(button);
	if (pointer_presses_len < LENGTH(pointer_presses))
		pointer_presses[pointer_presses_len++] = (struct pointer_press) {
			button, o->kind, n ? node_handle(n) : 0 };
}

/* The owner of a release is the owner of its press, as X11 reports a release
 * to the window that got the press. An owner that is gone or hidden by then
 * gets nothing. A press on the desktop is held by the root window in X11,
 * and AwesomeWM reads the child under the pointer from its release: root
 * bindings fire over the desktop, a wibox's over that wibox, none over a
 * window. */
static struct pointer_owner
pointer_release_owner(const struct pointer_press *press)
{
	struct pointer_owner now = pointer_owner_at(cursor->x, cursor->y);
	struct pointer_owner o = { .kind = press->kind };
	void *object = declare_handle_get(press->handle, NULL);

	switch (press->kind) {
	case OWNER_DESKTOP:
		if (now.kind == OWNER_DESKTOP || now.kind == OWNER_DRAWIN)
			return now;
		break;
	case OWNER_DRAWIN:
		o.drawin = object;
		if (o.drawin && o.drawin->visible)
			return o;
		break;
	case OWNER_CLIENT:
		o.c = object;
		o.titlebar = now.c == o.c ? now.titlebar : NULL;
		if (o.c)
			return o;
		break;
	default:
		break;
	}
	return (struct pointer_owner) { 0 };
}

void
axisnotify(struct wl_listener *listener, void *data)
{
	/* This event is forwarded by the cursor when a pointer emits an axis event,
	 * for example when you move the scroll wheel. */
	struct wlr_pointer_axis_event *event = data;
	wlr_idle_notifier_v1_notify_activity(idle_notifier, seat);
	some_notify_activity();

	struct pointer_owner owner = pointer_owner_at(cursor->x, cursor->y);

	/* Clay multiplies delta by ten: a wheel notch of 15 moves content
	 * 30 pixels. Wheel down moves the content up. */
	if (!session_is_locked() && event->delta != 0) {
		if (owner.kind == OWNER_DESKTOP || owner.kind == OWNER_DRAWIN) {
			if (event->orientation == WL_POINTER_AXIS_VERTICAL_SCROLL)
				declare_wheel(0, -event->delta / 5);
			else
				declare_wheel(-event->delta / 5, 0);
		}
		/* The inspector swallows input over its panel. Ordinary widgets
		 * still receive buttons 4/5 and clients still receive the axis. */
		if (declare_inspector_covers(cursor->x, cursor->y))
			return;
	}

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

		/* A tick is a press and a release at the pointer's owner. */
		for (int tick = 0; tick < ticks; tick++) {
			pointer_owner_button(&owner, button, true);
			pointer_owner_button(&owner, button, false);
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
#ifdef SOMEWM_BENCH
	bench_input_event_record();
#endif
	struct wlr_pointer_button_event *event = data;
	struct pointer_owner owner = {0};
	struct pointer_press press = {0};

	/* A pointer's button takes the cursor from the tool, as its motion does.
	 * Emulated presses carry no pointer. */
	if (event->pointer)
		cursor_tablet = NULL;

	/* Taken before the grabber check below: a release the grabber takes
	 * must not leave its press behind. */
	if (event->state == WL_POINTER_BUTTON_STATE_RELEASED)
		press = pointer_press_take(event->button);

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
	case WL_POINTER_BUTTON_STATE_PRESSED:
		cursor_mode = CurPressed;
		if (locked)
			break;

		owner = pointer_owner_at(cursor->x, cursor->y);

		/* For Lua lock, only allow interaction with the lock surface */
		if (some_is_lua_locked() && owner.drawin != some_get_lua_lock_surface())
			return;

		/* The Clay inspector's seat mirror learns every left press; a press
		 * inside its panel is the panel's, with the edge its next solve
		 * turns into a click, and reaches neither Lua nor a client. */
		{
			bool inside = declare_inspector_covers(cursor->x, cursor->y);

			declare_inspector_pointer(event->button == BTN_LEFT ? 1 : -1,
				inside && event->button == BTN_LEFT);
			if (inside)
				return;
		}

		/* A press a wibox or a root binding took stops here. A wibox click
		 * never reaches root bindings: AwesomeWM grabs root buttons on the
		 * root window, which a wibox click never reaches. */
		pointer_press_store(event->button, &owner);
		if (pointer_owner_button(&owner, event->button, true))
			return;

		if (owner.l && owner.l->lua_object) {
			/* Layer surface was clicked - grant keyboard focus if it wants it */
			LayerSurface *l = owner.l;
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
		} else if (owner.kind == OWNER_DESKTOP) {
			/* No root binding matched - update selmon based on cursor position */
			Monitor *mon = xytomon(cursor->x, cursor->y);
			if (mon && mon != selmon) {
				selmon = mon;
				/* Queue signal so Lua knows monitor changed */
				some_event_queue_global(SIG_SCREEN_FOCUS);
			}
		}

		break;
	case WL_POINTER_BUTTON_STATE_RELEASED:
		/* NOTE: C-level move/resize exit handling removed - Lua mousegrabber handles this now */
		cursor_mode = CurNormal;

		/* The inspector's mirror learns the left release wherever it lands;
		 * one inside the panel goes nowhere else, like its press. */
		declare_inspector_pointer(event->button == BTN_LEFT ? 0 : -1, false);
		if (declare_inspector_covers(cursor->x, cursor->y))
			goto release;

		if (press.kind != OWNER_NONE && !session_is_locked()) {
			owner = pointer_release_owner(&press);
			pointer_owner_button(&owner, event->button, false);
		}
		break;
	}

	/* Don't forward button event to client if mousegrabber started during
	 * Lua callback processing (e.g., awful.mouse.client.move() grabbed it).
	 * This ensures symmetric handling: if the press was consumed by starting
	 * a mousegrabber, the client never sees either press or release. */
	if (mousegrabber_isrunning())
		goto release;

	if (event->state == WL_POINTER_BUTTON_STATE_PRESSED && !locked
			&& owner.surface != seat->pointer_state.focused_surface
			&& seat->pointer_state.button_count == 0 && !seat->drag
			&& !cursor_tablet_takes(owner.surface))
		pointerfocus(owner.c, owner.surface, owner.sx, owner.sy, event->time_msec);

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

	/* Nested X11/Wayland backends create one pointer per output whose 0..1
	 * range covers only that output's host window (output_name). Without a
	 * mapping wlr_cursor spans the whole layout, so with 2+ outputs the
	 * cursor lands far from the real pointer. Resolved per event so output
	 * hotplug can never leave a stale mapping behind. */
	if (event->pointer->output_name) {
		Monitor *m = some_monitor_by_name(event->pointer->output_name);
		wlr_cursor_map_input_to_output(cursor, &event->pointer->base,
			m ? m->wlr_output : NULL);
	}

	if (!event->time_msec) /* this is 0 with virtual pointers */
		wlr_cursor_warp_absolute(cursor, &event->pointer->base, event->x, event->y);

	wlr_cursor_absolute_to_layout_coords(cursor, &event->pointer->base, event->x, event->y, &lx, &ly);
	dx = lx - cursor->x;
	dy = ly - cursor->y;
	motionnotify(event->time_msec, &event->pointer->base, dx, dy, dx, dy);
}

/* Helper function to emit mouse::leave on the object that previously had the mouse.
 * Also clears drawable_under_mouse tracking to emit leave on the drawable. */
void
mouse_emit_leave(lua_State *L)
{
	if (globalconf.mouse_under.type == UNDER_CLIENT) {
		client_t *c = globalconf.mouse_under.ptr.client;
		luaA_object_push(L, c);
		some_event_queue_signal0(L, -1, SIG_MOUSE_LEAVE);
		lua_pop(L, 1);
	} else if (globalconf.mouse_under.type == UNDER_DRAWIN) {
		drawin_t *d = globalconf.mouse_under.ptr.drawin;
		if (d->node && d->node->ui_box) {
			ui_box_pointer_leave(L);
		} else {
			luaA_object_push(L, d);
			if (lua_isnil(L, -1))
				warn("mouse::leave on unregistered drawin %p", (void*)d);
			some_event_queue_signal0(L, -1, SIG_MOUSE_LEAVE);
			lua_pop(L, 1);
		}
	}
	globalconf.mouse_under.type = UNDER_NONE;

	/* Also clear drawable tracking - emit leave on drawable if any */
	if (globalconf.drawable_under_mouse != NULL) {
		luaA_object_push(L, globalconf.drawable_under_mouse);
		some_event_queue_signal0(L, -1, SIG_MOUSE_LEAVE);
		lua_pop(L, 1);
		luaA_object_unref(L, globalconf.drawable_under_mouse);
		globalconf.drawable_under_mouse = NULL;
	}
}

/* Helper function to emit mouse::enter on a client */
void
mouse_emit_client_enter(lua_State *L, client_t *c)
{
	luaA_object_push(L, c);
	some_event_queue_signal0(L, -1, SIG_MOUSE_ENTER);
	lua_pop(L, 1);
	globalconf.mouse_under.type = UNDER_CLIENT;
	globalconf.mouse_under.ptr.client = c;
}

/* Helper function to emit mouse::enter on a drawin */
void
mouse_emit_drawin_enter(lua_State *L, drawin_t *d)
{
	if (!(d->node && d->node->ui_box)) {
		luaA_object_push(L, d);
		if (lua_isnil(L, -1))
			warn("mouse::enter on unregistered drawin %p", (void*)d);
		some_event_queue_signal0(L, -1, SIG_MOUSE_ENTER);
		lua_pop(L, 1);
	}
	globalconf.mouse_under.type = UNDER_DRAWIN;
	globalconf.mouse_under.ptr.drawin = d;
}

void
motionnotify(uint32_t time, struct wlr_input_device *device, double dx, double dy,
		double dx_unaccel, double dy_unaccel)
{
#ifdef SOMEWM_BENCH
	bench_input_event_record();
#endif
	double sx = 0, sy = 0;
	Client *c = NULL;
	drawin_t *drawin = NULL;
	drawable_t *titlebar_drawable = NULL;
	struct wlr_surface *surface = NULL;

	/* time is 0 in internal calls meant to restore pointer focus. */
	if (time) {
		cursor_tablet = find_tracked_tablet_by_device(device);
		wlr_relative_pointer_manager_v1_send_relative_motion(
				relative_pointer_mgr, seat, (uint64_t)time * 1000,
				dx, dy, dx_unaccel, dy_unaccel);

		/* Note: Constraint selection is done in focusclient(), not here.
		 * dwl/somewm previously iterated all constraints here which caused
		 * the "last constraint wins" bug breaking games like Minecraft. */

		if (active_constraint) {
			double cx, cy;
			if (active_constraint->surface == seat->pointer_state.focused_surface
					&& declare_surface_coords(active_constraint->surface,
						cursor->x, cursor->y, &cx, &cy)) {
				double sx_confined, sy_confined;
				if (wlr_region_confine(&active_constraint->region, cx, cy,
						cx + dx, cy + dy, &sx_confined, &sy_confined)) {
					dx = sx_confined - cx;
					dy = sy_confined - cy;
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

	xytonode(cursor->x, cursor->y, &surface, &c, NULL, &drawin, &titlebar_drawable, &sx, &sy);

	/* The Clay inspector's seat mirror: a moved cursor re-solves the panel
	 * it is over (and the one it left), for the hovered row. */
	declare_inspector_pointer(-1, false);

	/* A drag icon rides the pointer: its leaf is declared at the cursor
	 * on the output under it, so every motion re-declares. */
	if (seat->drag && seat->drag->icon)
		declare_mark_all_dirty();
	declare_cursor_changed();

    /* Accessibility observes real motion without taking the pointer grab.
     * Focus refreshes use time == 0 and must not count as shake samples. */
    if (time) {
        lua_State *L = globalconf_get_lua_State();
        lua_pushnumber(L, cursor->x);
        lua_pushnumber(L, cursor->y);
        luaA_signal_emit(L, "_accessibility::motion", 2);
    }

	/* If drag source became invalid, clear it. */
	if (seat->drag && drag_source_client) {
		bool valid = false;
		foreach(elem, globalconf.clients)
			if (*elem == drag_source_client) { valid = true; break; }
		if (!valid)
			drag_source_client = NULL;
	}

	/* During active drag over compositor surfaces (wibars), don't clear
	 * drag focus - that would cancel the drag on drop. Instead, keep
	 * sending motion events with coordinates projected onto the focused
	 * surface so the source app knows the pointer is outside its window
	 * (e.g., Firefox uses out-of-bounds coords to trigger tab detach). */
	if (seat->drag && drag_source_client && !surface) {
		struct wlr_surface *source_surface = client_surface(drag_source_client);
		if (source_surface) {
			double fx, fy;
			if (declare_surface_coords(source_surface, cursor->x, cursor->y, &fx, &fy)) {
				if (seat->pointer_state.focused_surface != source_surface)
					wlr_seat_pointer_notify_enter(seat, source_surface, fx, fy);
				wlr_seat_pointer_notify_motion(seat, time, fx, fy);
			}
		}
		return;
	}

	/* If mousegrabber is active, route event to Lua callback (AwesomeWM behavior:
	 * check mousegrabber BEFORE enter/leave signals to filter them during grabs).
	 * A focus refresh (time == 0) is no mouse event for the callback. */
	if (mousegrabber_isrunning()) {
		if (time)
			event_handle_mousegrabber(cursor->x, cursor->y, 0);
		return; /* Don't process event further (skip enter/leave signals, pointerfocus) */
	}

	/* Track which object is under the cursor and emit enter/leave/move signals
	 * (only when mousegrabber is NOT active - filtered above) */
	if (time && !globalconf.mouse_under.ignore_next_enter_leave) {
		lua_State *L = globalconf_get_lua_State();

		if (c) {
			/* Mouse is over a client */
			if (globalconf.mouse_under.type != UNDER_CLIENT ||
			    globalconf.mouse_under.ptr.client != c) {
				/* Different object - emit leave on old, enter on new */
				mouse_emit_leave(L);
				mouse_emit_client_enter(L, c);
			}

			/* Always emit mouse::move on current client (coalesced per frame) */
			luaA_object_push(L, c);
			if (lua_isnil(L, -1)) {
				warn("mouse::move on unregistered client %p", (void*)c);
			}
			some_event_queue_move(L, -1,
				(int)(cursor->x - c->geometry.x - client_border(c)),
				(int)(cursor->y - c->geometry.y - client_border(c)));
			lua_pop(L, 1);

			/* Check if mouse is over a titlebar drawable - emit signals for widget hover */
			if (titlebar_drawable) {
				luaA_object_push(L, c);
				luaA_object_push_item(L, -1, titlebar_drawable);
				if (lua_isnil(L, -1)) {
					lua_pop(L, 2);
				} else {
				event_drawable_under_mouse(L, -1);

				/* Emit mouse::move on titlebar drawable with local coordinates */
				int tb_x = (int)(cursor->x - c->geometry.x - client_border(c));
				int tb_y = (int)(cursor->y - c->geometry.y - client_border(c));
				client_get_drawable_offset(c, &tb_x, &tb_y);
				some_event_queue_move(L, -1, tb_x, tb_y);

				lua_pop(L, 2);  /* pop drawable and client */
				}
			} else if (globalconf.drawable_under_mouse) {
				/* Left titlebar area - emit leave on previous drawable */
				lua_pushnil(L);
				event_drawable_under_mouse(L, -1);
				lua_pop(L, 1);
			}

		} else if (drawin) {
			/* Mouse over drawin - emit signals on drawable for widget hover */
			if (globalconf.mouse_under.type != UNDER_DRAWIN ||
			    globalconf.mouse_under.ptr.drawin != drawin) {
				mouse_emit_leave(L);
				mouse_emit_drawin_enter(L, drawin);
			}

			if (drawin->node && drawin->node->ui_box) {
				ui_box_pointer_move(L, drawin, (int)cursor->x - drawin->x,
					(int)cursor->y - drawin->y);
			} else {
				luaA_object_push(L, drawin);
				if (lua_isnil(L, -1)) {
					warn("mouse event on unregistered drawin %p", (void*)drawin);
					lua_pop(L, 1);
				} else {
					luaA_object_push_item(L, -1, drawin->drawable);
					event_drawable_under_mouse(L, -1);
					some_event_queue_move(L, -1,
						(int)cursor->x - drawin->x,
						(int)cursor->y - drawin->y);
					lua_pop(L, 2);
				}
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

	/* A held button keeps the motion with the surface that has it. The pick
	 * above still says what is under the pointer. */
	Client *held_client = NULL;
	struct wlr_surface *held_surface = seat->pointer_state.focused_surface;
	bool held = seat->pointer_state.button_count > 0 && !seat->drag
		&& surface != held_surface
		&& toplevel_from_wlr_surface(held_surface, &held_client, NULL) >= 0;

	/* If no client surface gets the motion, set the cursor image.
	 * Check if pointer is over a drawin with a custom cursor first. */
	if (!surface && !held && !seat->drag) {
		const char *name = drawin && drawin->node && drawin->node->ui_box
			? ui_box_pointer_cursor(drawin) : drawin ? drawin->cursor : NULL;
		if (name)
			cursor_set_xcursor(name);
		else
			cursor_set_xcursor(selected_root_cursor ? selected_root_cursor : "default");
	}

	/* Tablet-capable clients should receive stylus motion via tablet-v2 only.
	 * Suppress wl_pointer motion emulation to avoid duplicate events in apps
	 * like Krita's tablet tester. Focus refreshes (time == 0, e.g. after
	 * every frame) must not hand the pointer back while the tool is there. */
	if (!seat->drag && cursor_tablet_takes(surface)) {
		wlr_seat_pointer_notify_clear_focus(seat);
		return;
	}

	if (held) {
		/* The surface can move while the pointer stays outside it. Use its
		 * current placement, including decorations and subsurface offsets. */
		if (declare_surface_coords(held_surface, cursor->x, cursor->y, &sx, &sy))
			pointerfocus(held_client, held_surface, sx, sy, time);
	} else
		pointerfocus(c, surface, sx, sy, time);
}

/* Whether the surface belongs to an ext-session-lock client's lock surface
 * for some output, the one client allowed the pointer while locked. */
static bool
surface_is_session_lock(struct wlr_surface *surface)
{
	Monitor *m;

	wl_list_for_each(m, &mons, link)
		if (m->lock_surface && m->lock_surface->surface == surface)
			return true;
	return false;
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

	/* Don't give pointer focus to a desktop client while the session is
	 * locked. The lock backdrop takes every point below it (declare.c),
	 * so the only surface that can reach here is an ext-session-lock
	 * client's own, and that one keeps the pointer: swaylock and its kind
	 * need motion. */
	if (session_is_locked() && !surface_is_session_lock(surface)) {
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

int
keybinding(uint32_t mods, uint32_t keycode, xkb_keysym_t sym, xkb_keysym_t base_sym, bool is_keypress)
{
	client_t *focused;
	struct wlr_surface *surface;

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
#ifdef SOMEWM_BENCH
	bench_input_event_record();
#endif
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
		 * keyrepeat only matters for key down condition */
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

/* keyboard-shortcuts-inhibit-v1: lets a client (lan-mouse capture surface,
 * VM viewer, remote desktop, nested compositor) receive key combos that
 * would otherwise trigger compositor keybindings. Like sway, every inhibitor
 * is activated right away; whether it applies is decided per key event by
 * checking it against the surface that currently has keyboard focus. */
void
createshortcutsinhibitor(struct wl_listener *listener, void *data)
{
	struct wlr_keyboard_shortcuts_inhibitor_v1 *inhibitor = data;
	wlr_keyboard_shortcuts_inhibitor_v1_activate(inhibitor);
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
cursorwarptohint(void)
{
	double sx = active_constraint->current.cursor_hint.x;
	double sy = active_constraint->current.cursor_hint.y;
	double x0, y0, x1, y1;

	/* The layout-to-surface transformation is affine; invert it from
	 * two points. */
	if (!active_constraint->current.cursor_hint.enabled
			|| !declare_surface_coords(active_constraint->surface, 0, 0, &x0, &y0)
			|| !declare_surface_coords(active_constraint->surface, 1, 1, &x1, &y1)
			|| x1 == x0 || y1 == y0)
		return;

	wlr_cursor_warp(cursor, NULL, (sx - x0) / (x1 - x0), (sy - y0) / (y1 - y0));
	wlr_seat_pointer_warp(active_constraint->seat, sx, sy);
	declare_cursor_changed();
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
	case WLR_INPUT_DEVICE_TABLET:
		createtablet(wlr_tablet_from_input_device(device));
		break;
	case WLR_INPUT_DEVICE_TABLET_PAD:
		createtabletpad(wlr_tablet_pad_from_input_device(device));
		break;
	case WLR_INPUT_DEVICE_TOUCH:
		createtouch(wlr_touch_from_input_device(device));
		break;
	case WLR_INPUT_DEVICE_SWITCH:
		createswitch(wlr_switch_from_input_device(device));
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

/* Determine device type string for input rule matching */
static const char *
get_input_device_type(struct wlr_input_device *base)
{
	switch (base->type) {
	case WLR_INPUT_DEVICE_KEYBOARD:
		return "keyboard";
	case WLR_INPUT_DEVICE_POINTER: {
		struct libinput_device *libinput_dev =
			wlr_libinput_get_device_handle(base);
		return libinput_device_config_tap_get_finger_count(libinput_dev) > 0
			? "touchpad" : "pointer";
	}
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
			int rel_x = (int)lx - c->geometry.x - client_border(c);
			int rel_y = (int)ly - c->geometry.y - client_border(c);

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
	if (!surface || !declare_surface_coords(surface, lx, ly, &sx, &sy))
		return;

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
		if (cursor_tablet == tt)
			cursor_tablet = NULL;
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

static void
createswitch(struct wlr_switch *sw)
{
	TrackedSwitch *ts = ecalloc(1, sizeof(*ts));

	ts->switch_dev = sw;
	LISTEN(&sw->events.toggle, &ts->toggle, switchevent);
	LISTEN(&sw->base.events.destroy, &ts->destroy, destroyswitchtracker);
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

	if (cursor_tablet == tt)
		cursor_tablet = NULL;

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

static void
destroyswitchtracker(struct wl_listener *listener, void *data)
{
	TrackedSwitch *ts = wl_container_of(listener, ts, destroy);
	wl_list_remove(&ts->toggle.link);
	wl_list_remove(&ts->destroy.link);
	free(ts);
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

/* Input follows the content's rounded box, unless the drawin passes it through. */
bool
drawin_accepts_input_at(drawin_t *d, double local_x, double local_y)
{
	if (!d)
		return true;
	if (d->input_passthrough)
		return false;
	double r = d->node->words.radius;
	if (r <= 0)
		return true;
	double dx = local_x < r ? r - local_x
		: local_x > d->width - r ? local_x - (d->width - r) : 0;
	double dy = local_y < r ? r - local_y
		: local_y > d->height - r ? local_y - (d->height - r) : 0;
	return dx == 0 || dy == 0 || dx * dx + dy * dy <= r * r;
}

/* WAYLAND-DEVIATION: pdrawable parameter for titlebar hit-testing
 * AwesomeWM: Uses client_get_drawable_offset() to iterate titlebar geometries
 * after receiving a frame_window event (objects/client.c:3501).
 * somewm: the declared tree names what is under the point (declare_hit_at),
 * a titlebar's drawable included, so the drawable comes straight from the
 * walk rather than from post-hoc geometry iteration.
 */
void
xytonode(double x, double y, struct wlr_surface **psurface,
		Client **pc, LayerSurface **pl, drawin_t **pd, drawable_t **pdrawable, double *nx, double *ny)
{
	struct declare_hit hit;
	Client *c = NULL;
	LayerSurface *l = NULL;
	drawin_t *d = NULL;
	drawable_t *titlebar_drawable = NULL;

	declare_hit_at(x, y, &hit);
	switch (hit.kind) {
	case DECLARE_KIND_CLIENT:
		c = hit.object;
		break;
	case DECLARE_KIND_LAYER:
		l = hit.object;
		break;
	case DECLARE_KIND_DRAWIN:
		d = hit.object;
		break;
	case DECLARE_KIND_TITLEBAR:
		titlebar_drawable = hit.object;
		c = titlebar_drawable->owner.client;
		break;
	default:
		break;
	}

	if (psurface) *psurface = hit.surface;
	if (pc) *pc = c;
	if (pl) *pl = l;
	if (pd) *pd = d;
	if (pdrawable) *pdrawable = titlebar_drawable;
	if (nx) *nx = hit.sx;
	if (ny) *ny = hit.sy;
}

struct cursor_image cursor_image;

static void
cursor_surface_forget(void)
{
	if (!cursor_image.surface)
		return;
	wl_list_remove(&cursor_image.surface_destroy.link);
	wl_list_remove(&cursor_image.surface_commit.link);
	declare_cursor_node_forget();
	cursor_image.surface = NULL;
	cursor_image.render_owner = NULL;
}

static void
cursor_surface_destroy(struct wl_listener *listener, void *data)
{
	cursor_surface_forget();
	cursor_image.gen++;
	declare_cursor_changed();
}

/* A commit can move the hotspot by the buffer offset (wl_pointer.set_cursor)
 * and change the size the leaf is declared at. */
static void
cursor_surface_commit(struct wl_listener *listener, void *data)
{
	cursor_image.hotspot_x -= cursor_image.surface->current.dx;
	cursor_image.hotspot_y -= cursor_image.surface->current.dy;
	cursor_image.gen++;
	declare_cursor_changed();
}

static void
cursor_surface_drop(void)
{
	if (!cursor_image.surface)
		return;
	cursor_surface_forget();
}

void
cursor_set_xcursor(const char *name)
{
	if (!cursor_image.surface && cursor_image.name
			&& !strcmp(cursor_image.name, name))
		return;
	cursor_surface_drop();
	free(cursor_image.name);
	cursor_image.name = strdup(name);
	cursor_image.gen++;
	declare_cursor_changed();
}

/* A NULL surface hides the pointer, as wl_pointer.set_cursor says. */
void
cursor_set_surface(struct wlr_surface *surface, int hotspot_x, int hotspot_y)
{
    declare_cursor_magnify(1, 0);
	if (surface == cursor_image.surface && !cursor_image.name
			&& hotspot_x == cursor_image.hotspot_x
			&& hotspot_y == cursor_image.hotspot_y)
		return;
	if (surface != cursor_image.surface) {
		cursor_surface_drop();
		if (surface) {
			cursor_image.surface = surface;
			cursor_image.surface_destroy.notify = cursor_surface_destroy;
			wl_signal_add(&surface->events.destroy, &cursor_image.surface_destroy);
			cursor_image.surface_commit.notify = cursor_surface_commit;
			wl_signal_add(&surface->events.commit, &cursor_image.surface_commit);
		}
	}
	free(cursor_image.name);
	cursor_image.name = NULL;
	cursor_image.hotspot_x = hotspot_x;
	cursor_image.hotspot_y = hotspot_y;
	cursor_image.gen++;
	declare_cursor_changed();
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
	 * actually has pointer focus first. */
	if (event->seat_client == seat->pointer_state.focused_client)
		cursor_set_surface(event->surface, event->hotspot_x, event->hotspot_y);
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
		cursor_set_xcursor(wlr_cursor_shape_v1_name(event->shape));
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
destroydrag(struct wl_listener *listener, void *data)
{
	Client *c = globalconf.focus.client;

	/* wlroots clears seat->drag before emitting destroy. Restore the
	 * focus border that focusclient suppresses while dragging. */
	if (c) {
		if (!client_is_unmanaged(c))
			client_set_border_color(c, get_focuscolor());
		focusclient(c, 0);
	} else {
		focus_restore(selmon);
	}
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
	declare_drag_node_forget();
	declare_mark_all_dirty();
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

	LISTEN_STATIC(&drag->icon->events.destroy, destroydragicon);
	declare_mark_all_dirty();
}
