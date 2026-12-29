#include "luaa.h"
#include "declare.h"
#include "clay_impl.h"
#include "render_text.h"
#include "widget.h"
#include "draw.h"  /* Must be before globalconf.h to avoid type conflicts */
#include "globalconf.h"

/* Include LuaJIT header for luaJIT_setmode() if available.
 * This is needed to disable JIT during config load for reliable hook triggering. */
#if defined(__has_include)
#if __has_include(<luajit.h>)
#include <luajit.h>
#endif
#endif

#include "objects/tag.h"
#include "objects/node_face.h"
#include "objects/client.h"
#include "objects/screen.h"
#include "objects/output.h"
#include "objects/drawin.h"
#include "objects/layer_surface.h"
#include "objects/drawable.h"
#include "objects/signal.h"
#include "objects/spawn.h"
#include "objects/key.h"
#include "objects/keybinding.h"
#include "objects/keygrabber.h"
#include "objects/mousegrabber.h"
#include "objects/gesture.h"
/* objects/awesome.h merged into this file */
#include "ewmh.h"
#include "objects/ipc.h"
#include "objects/root.h"
#include "objects/button.h"
#include "objects/mouse.h"
#include "objects/selection_getter.h"
#include "objects/selection_acquire.h"
#include "objects/selection_transfer.h"
#include "objects/selection_watcher.h"
#include "objects/systray.h"
#include "selection.h"
#include "common/luaobject.h"
#include "objects/window.h"
#include "dbus.h"
#include "shadow.h"
#include "event_queue.h"
#include "pam_auth.h"

/* Forward declaration for Lua state recreation (used by config timeout handler) */
static lua_State *luaA_create_fresh_state(void);
#include "common/luaclass.h"
#include "common/lualib.h"
#ifdef HAVE_EXECINFO
#include <execinfo.h>
#endif
#ifdef HAVE_MALLINFO2
#include <malloc.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <unistd.h>
#include <sys/stat.h>
#include <signal.h>
#include <glib.h>
#include <limits.h>
#include <setjmp.h>
#include <dlfcn.h>
#include <time.h>

/* Includes merged from objects/awesome.c */
#include "somewm_api.h"
#include "somewm_internal.h"
#include "protocols.h"
#include "input.h"
#include "window.h"
#include "color.h"
#include "xkb.h"
#include <xkbcommon/xkbcommon.h>
#include <wayland-server-core.h>
#include <wlr/backend/wayland.h>
#include <wlr/types/wlr_buffer.h>
#include <drm_fourcc.h>
#include <cairo/cairo.h>

/* Config loading timeout state (for graceful fallback on hanging configs) */
static volatile sig_atomic_t config_timeout_fired = 0;
static lua_State *config_timeout_L = NULL;
static sigjmp_buf config_timeout_jmp;
static volatile sig_atomic_t config_timeout_jmp_valid = 0;

/* Legacy global Lua state pointer - now just an alias for globalconf.L */
lua_State *globalconf_L = NULL;

/* Global configuration structure instance */
awesome_t globalconf;

/* argv used to run somewm (stored separately from globalconf, matching
 * AwesomeWM's static awesome_argv pattern so memset of globalconf can't
 * clobber it). */
static char **somewm_argv;

void
luaA_set_argv(char **argv)
{
    somewm_argv = argv;
}

/* X11 atom stubs */
xcb_atom_t WM_TAKE_FOCUS = 0;
xcb_atom_t _NET_STARTUP_ID = 0;
xcb_atom_t WM_DELETE_WINDOW = 0;
xcb_atom_t WM_PROTOCOLS = 0;

/* EWMH atoms - Extended Window Manager Hints for XWayland compatibility */

/* Root Window Atoms (WM capabilities) */
xcb_atom_t _NET_SUPPORTED = 0;
xcb_atom_t _NET_SUPPORTING_WM_CHECK = 0;
xcb_atom_t _NET_CLIENT_LIST = 0;
xcb_atom_t _NET_CLIENT_LIST_STACKING = 0;
xcb_atom_t _NET_NUMBER_OF_DESKTOPS = 0;
xcb_atom_t _NET_DESKTOP_NAMES = 0;
xcb_atom_t _NET_CURRENT_DESKTOP = 0;
xcb_atom_t _NET_ACTIVE_WINDOW = 0;
xcb_atom_t _NET_CLOSE_WINDOW = 0;
xcb_atom_t _NET_WM_NAME = 0;
xcb_atom_t _NET_WM_VISIBLE_NAME = 0;
xcb_atom_t _NET_WM_ICON_NAME = 0;
xcb_atom_t _NET_WM_VISIBLE_ICON_NAME = 0;
xcb_atom_t _NET_DESKTOP_GEOMETRY = 0;
xcb_atom_t _NET_DESKTOP_VIEWPORT = 0;
xcb_atom_t _NET_WORKAREA = 0;

/* Client Window Atoms (client properties) */
xcb_atom_t _NET_WM_DESKTOP = 0;
xcb_atom_t _NET_WM_STATE = 0;
xcb_atom_t _NET_WM_STATE_STICKY = 0;
xcb_atom_t _NET_WM_STATE_SKIP_TASKBAR = 0;
xcb_atom_t _NET_WM_STATE_FULLSCREEN = 0;
xcb_atom_t _NET_WM_STATE_MAXIMIZED_HORZ = 0;
xcb_atom_t _NET_WM_STATE_MAXIMIZED_VERT = 0;
xcb_atom_t _NET_WM_STATE_ABOVE = 0;
xcb_atom_t _NET_WM_STATE_BELOW = 0;
xcb_atom_t _NET_WM_STATE_MODAL = 0;
xcb_atom_t _NET_WM_STATE_HIDDEN = 0;
xcb_atom_t _NET_WM_STATE_DEMANDS_ATTENTION = 0;

/* Window Type Atoms */
xcb_atom_t _NET_WM_WINDOW_TYPE = 0;
xcb_atom_t _NET_WM_WINDOW_TYPE_DESKTOP = 0;
xcb_atom_t _NET_WM_WINDOW_TYPE_DOCK = 0;
xcb_atom_t _NET_WM_WINDOW_TYPE_TOOLBAR = 0;
xcb_atom_t _NET_WM_WINDOW_TYPE_MENU = 0;
xcb_atom_t _NET_WM_WINDOW_TYPE_UTILITY = 0;
xcb_atom_t _NET_WM_WINDOW_TYPE_SPLASH = 0;
xcb_atom_t _NET_WM_WINDOW_TYPE_DIALOG = 0;
xcb_atom_t _NET_WM_WINDOW_TYPE_DROPDOWN_MENU = 0;
xcb_atom_t _NET_WM_WINDOW_TYPE_POPUP_MENU = 0;
xcb_atom_t _NET_WM_WINDOW_TYPE_TOOLTIP = 0;
xcb_atom_t _NET_WM_WINDOW_TYPE_NOTIFICATION = 0;
xcb_atom_t _NET_WM_WINDOW_TYPE_COMBO = 0;
xcb_atom_t _NET_WM_WINDOW_TYPE_DND = 0;
xcb_atom_t _NET_WM_WINDOW_TYPE_NORMAL = 0;

/* Icon & PID Atoms */
xcb_atom_t _NET_WM_ICON = 0;
xcb_atom_t _NET_WM_PID = 0;

/* Strut Atom */
xcb_atom_t _NET_WM_STRUT_PARTIAL = 0;

/* UTF8_STRING atom for text properties */
xcb_atom_t UTF8_STRING = 0;

/* Global handler storage for object property miss handlers */
luaA_class_handlers_t client_handlers = {LUA_REFNIL, LUA_REFNIL};
luaA_class_handlers_t tag_handlers = {LUA_REFNIL, LUA_REFNIL};
luaA_class_handlers_t screen_handlers = {LUA_REFNIL, LUA_REFNIL};
luaA_class_handlers_t mouse_handlers = {LUA_REFNIL, LUA_REFNIL};

/* ==========================================================================
 * Lua Lock/Idle API State
 * ========================================================================== */

/* Lock state for Lua-controlled lockscreen */
static int lua_locked = 0;           /* Is session locked via Lua API? */
static int lua_authenticated = 0;    /* Has authenticate() succeeded since last lock? */
/* CLOCK_MONOTONIC microseconds before which authenticate() checks no password */
static int64_t lua_auth_deadline_usec = 0;
static char lua_auth_message[PAM_AUTH_MSG_LEN];  /* PAM's text from the last failure */
static drawin_t *lua_lock_surface = NULL;  /* Registered lock surface (wibox) */
static int lua_lock_surface_ref = LUA_NOREF;  /* Lua registry ref to prevent GC */

/* Lock cover surfaces for multi-monitor support */
#define MAX_LOCK_COVERS 16
static drawin_t *lua_lock_covers[MAX_LOCK_COVERS];
static int lua_lock_cover_refs[MAX_LOCK_COVERS];
static int lua_lock_cover_count = 0;

/* Lock/idle/DPMS API declarations in somewm_api.h */

/* Idle timeout management */
typedef struct {
    char *name;                      /* Timeout name (for lookup/removal) */
    int seconds;                     /* Timeout duration in seconds */
    int lua_callback_ref;            /* Lua registry reference to callback */
    struct wl_event_source *timer;   /* Wayland event loop timer */
    bool fired;                      /* Has this timeout fired since last activity? */
} IdleTimeout;

#define MAX_IDLE_TIMEOUTS 32
static IdleTimeout idle_timeouts[MAX_IDLE_TIMEOUTS];
static int idle_timeout_count = 0;
static bool user_is_idle = false;    /* Global idle state */

/* Flag whether idle timers have been inhibited. */
static bool idle_timers_inhibited = false;

/* Lua-level idle inhibition (set via awesome.idle_inhibit). */
static bool lua_idle_inhibited = false;

/* D-Bus library functions from dbus.c */
extern const struct luaL_Reg awesome_dbus_lib[];

/* Forward declaration */
static int luaA_dofunction_on_error(lua_State *L);

/* ==========================================================================
 * Signal emitters (AwesomeWM API parity)
 * ========================================================================== */

/** Emit the "refresh" signal.
 * Called before each display refresh to allow Lua to update state.
 */
void
luaA_emit_refresh(void)
{
    lua_State *L = globalconf_get_lua_State();
    if (L)
        luaA_signal_emit(L, "refresh", 0);
}

/* ==========================================================================
 * Debug handlers (AwesomeWM API parity)
 * ========================================================================== */

/** Handle missing property access on a Lua object.
 * Emits the "debug::index::miss" signal for debugging.
 * \param L The Lua state.
 * \param obj The object being accessed (may be NULL).
 * \return 0 (no return values).
 */
int
luaA_class_index_miss_property(lua_State *L, lua_object_t *obj)
{
    (void)obj;
    luaA_signal_emit(L, "debug::index::miss", 2);
    return 0;
}

/** Handle missing property assignment on a Lua object.
 * Emits the "debug::newindex::miss" signal for debugging.
 * \param L The Lua state.
 * \param obj The object being modified (may be NULL).
 * \return 0 (no return values).
 */
int
luaA_class_newindex_miss_property(lua_State *L, lua_object_t *obj)
{
    (void)obj;
    luaA_signal_emit(L, "debug::newindex::miss", 3);
    return 0;
}

/* ==========================================================================
 * Core functions
 * ========================================================================== */

/** Cleanup function called before exit or exec.
 * \param restart True if we're about to restart (exec self).
 */
static void
awesome_atexit(bool restart)
{
    /* Reset signal handlers */
    signal(SIGINT, SIG_DFL);
    signal(SIGTERM, SIG_DFL);
    signal(SIGCHLD, SIG_DFL);

    /* Cleanup Lua state if not restarting (restart will exec over it) */
    if (!restart && globalconf.L) {
        luaA_cleanup();
    }
}

/** Pending GLib idle source ID for awesome.restart(), or 0 if none. */
static guint hot_reload_idle_id = 0;

/** GLib idle callback for deferred hot-reload.
 * We can't tear down the Lua state while inside a Lua pcall,
 * so we defer to the next idle iteration of the event loop.
 */
static gboolean
hot_reload_idle_callback(gpointer data)
{
    (void)data;
    hot_reload_idle_id = 0;
    /* A second awesome.restart() queues a second idle. The reload turns the
     * main loop over itself now, so that idle can fire from inside the first
     * reload, and a reload inside a reload tears down a state that is already
     * half gone. */
    if (globalconf.hot_reload_in_progress) {
        fprintf(stderr, "somewm: hot-reload: already in progress, "
            "ignoring the queued restart\n");
        return G_SOURCE_REMOVE;
    }
    luaA_hot_reload();
    return G_SOURCE_REMOVE;  /* One-shot */
}

/** awesome.exec(cmd) - Replace compositor with another program.
 * \param cmd Command to execute (parsed by shell).
 * \return Never returns on success.
 */
static int
luaA_exec(lua_State *L)
{
    const char *cmd = luaL_checkstring(L, 1);
    /* Use restart=true to skip luaA_cleanup() - we're still inside a Lua
     * call so destroying the Lua state here would be undefined behavior.
     * The exec will replace the process image anyway. */
    awesome_atexit(true);
    a_exec(cmd);
    return 0;  /* Never reached on success */
}

/** awesome.kill(pid, sig) - Send signal to a process.
 * \param pid Process ID.
 * \param sig Signal number.
 * \return true on success, false on error.
 */
static int
luaA_kill(lua_State *L)
{
    pid_t pid = luaL_checkinteger(L, 1);
    int sig = luaL_checkinteger(L, 2);
    int result = kill(pid, sig);
    lua_pushboolean(L, result == 0);
    return 1;
}

/** awesome.load_image(filename) - Load an image file.
 * \param filename Path to image file.
 * \return (surface, nil) on success, (nil, error_message) on failure.
 */
static int
luaA_load_image(lua_State *L)
{
    const char *filename = luaL_checkstring(L, 1);
    GError *error = NULL;
    cairo_surface_t *surface = draw_load_image(L, filename, &error);

    if (surface) {
        /* Push the surface - the draw module handles the Lua userdata wrapper */
        lua_pushlightuserdata(L, surface);
        lua_pushnil(L);
    } else {
        lua_pushnil(L);
        if (error) {
            lua_pushstring(L, error->message);
            g_error_free(error);
        } else {
            lua_pushliteral(L, "unknown error");
        }
    }
    return 2;
}

/** Lua panic handler - called on unprotected errors.
 * \param L The Lua state.
 * \return 0 (never returns normally).
 */
static int
luaA_panic(lua_State *L)
{
    warn("unprotected error in call to Lua API: %s", lua_tostring(L, -1));
#ifdef HAVE_EXECINFO
    void *frames[64];
    int count = backtrace(frames, sizeof(frames) / sizeof(frames[0]));
    backtrace_symbols_fd(frames, count, STDERR_FILENO);
#endif
#if LUA_VERSION_NUM >= 502 || defined(LUA_JITLIBNAME)
    /* Lua 5.4+ resets the stack before panic; C-to-Lua errors (LGI) can lack Lua frames.
     * The Lua trace can be empty, so the C backtrace, where available, is the reliable part. */
    luaL_traceback(L, L, "panic", 1);
    fprintf(stderr, "%s\n", lua_tostring(L, -1));
#endif
    return 0;
}

/** awesome.restart() - Hot-reload the Lua state.
 * Defers the reload to the next idle iteration of the event loop
 * so we're not tearing down Lua while inside a Lua pcall.
 * Wayland clients survive; only the Lua VM is rebuilt.
 */
static int
luaA_restart(lua_State *L)
{
    (void)L;
    if (globalconf.hot_reload_in_progress || hot_reload_idle_id != 0)
        return 0;
    /* Defer to next event loop iteration */
    hot_reload_idle_id = g_idle_add(hot_reload_idle_callback, NULL);
    return 0;
}

/* ==========================================================================
 * awesome module (merged from objects/awesome.c)
 * ==========================================================================
 * The "awesome" global provides compositor control functions.
 * This matches AwesomeWM's luaa.c structure where the awesome module is
 * defined alongside other Lua infrastructure.
 */

/* Forward declarations for awesome module */
static int luaA_awesome_index(lua_State *L);

/** awesome.xrdb_get_value(resource_class, resource_name) - Get xrdb value
 * Delegates to Lua implementation for xrdb compatibility in Wayland.
 * \param resource_class Resource class (usually empty string)
 * \param resource_name Resource name (e.g., "background", "Xft.dpi")
 * \return Resource value string or nil if not found
 */
static int
luaA_awesome_xrdb_get_value(lua_State *L)
{
	const char *resource_class;
	const char *resource_name;

	resource_class = luaL_optstring(L, 1, "");
	resource_name = luaL_checkstring(L, 2);

	lua_getglobal(L, "require");
	lua_pushliteral(L, "gears.xresources");
	lua_call(L, 1, 1);

	lua_getfield(L, -1, "get_value");
	lua_pushstring(L, resource_class);
	lua_pushstring(L, resource_name);
	lua_call(L, 2, 1);

	return 1;
}

/** awesome.quit([code]) - Quit the compositor with an optional exit code.
 * \param L The Lua VM state.
 * \lparam code Optional exit code (default 0). Use 1 for cold restart,
 *              2 for rebuild+restart (handled by somewm-session wrapper).
 */
static int
luaA_awesome_quit(lua_State *L)
{
	globalconf.exit_code = luaL_optinteger(L, 1, 0);
	some_compositor_quit();
	return 0;
}

/** awesome.new_client_placement - Get/set new client placement mode */
static int
luaA_awesome_new_client_placement(lua_State *L)
{
	if (lua_gettop(L) >= 1) {
		int placement = 0;
		if (lua_isnumber(L, 1)) {
			placement = (int)lua_tonumber(L, 1);
		} else if (lua_isstring(L, 1)) {
			const char *str = lua_tostring(L, 1);
			if (strcmp(str, "slave") == 0) {
				placement = 1;
			} else if (strcmp(str, "master") == 0) {
				placement = 0;
			}
		}
		some_set_new_client_placement(placement);
		return 0;
	}
	lua_pushnumber(L, some_get_new_client_placement());
	return 1;
}

/** awesome.get_cursor_position() - Get current cursor position */
static int
luaA_awesome_get_cursor_position(lua_State *L)
{
	double x, y;

	some_get_cursor_position(&x, &y);

	lua_newtable(L);
	lua_pushnumber(L, x);
	lua_setfield(L, -2, "x");
	lua_pushnumber(L, y);
	lua_setfield(L, -2, "y");
	return 1;
}

/** awesome.get_cursor_monitor() - Get monitor under cursor */
static int
luaA_awesome_get_cursor_monitor(lua_State *L)
{
	Monitor *m = some_monitor_at_cursor();

	if (m)
		lua_pushlightuserdata(L, m);
	else
		lua_pushnil(L);
	return 1;
}

/** awesome.connect_signal(name, callback) - Connect to a global signal */
static int
luaA_awesome_connect_signal(lua_State *L)
{
	const char *name = luaL_checkstring(L, 1);
	const void *ref;
	luaL_checktype(L, 2, LUA_TFUNCTION);

	lua_pushvalue(L, 2);
	ref = luaA_object_ref(L, -1);

	luaA_signal_connect(name, ref);

	return 0;
}

/** awesome.disconnect_signal(name, callback) - Disconnect from a global signal */
static int
luaA_awesome_disconnect_signal(lua_State *L)
{
	const char *name = luaL_checkstring(L, 1);
	const void *ref;
	luaL_checktype(L, 2, LUA_TFUNCTION);

	ref = lua_topointer(L, 2);
	if (luaA_signal_disconnect(name, ref))
		luaA_object_unref(L, ref);

	return 0;
}

/** awesome.emit_signal(name, ...) - Emit a global signal */
static int
luaA_awesome_emit_signal(lua_State *L)
{
	const char *name = luaL_checkstring(L, 1);
	int nargs = lua_gettop(L) - 1;

	luaA_signal_emit(L, name, nargs);

	return 0;
}

/** awesome._get_key_name(keysym) - Get human-readable key name */
static int
luaA_awesome_get_key_name(lua_State *L)
{
	xkb_keysym_t keysym;
	char keysym_name[64];
	char utf8[8] = {0};

	if (lua_type(L, 1) == LUA_TNUMBER) {
		keysym = (xkb_keysym_t)lua_tonumber(L, 1);
	} else if (lua_type(L, 1) == LUA_TSTRING) {
		const char *key_str = lua_tostring(L, 1);
		keysym = XKB_KEY_NoSymbol;
		/* "#keycode", the form awful.key keygroups use. The name is the
		 * key's level 0 symbol in the first layout. */
		if (key_str[0] == '#') {
			if (key_str[1] >= '0' && key_str[1] <= '9') {
				char *end = NULL;
				unsigned long kc = strtoul(key_str + 1, &end, 10);
				struct xkb_keymap *keymap = some_xkb_get_keymap();
				const xkb_keysym_t *syms;
				if (*end == '\0' && kc <= UINT32_MAX && keymap
						&& xkb_keymap_key_get_syms_by_level(
							keymap, (xkb_keycode_t)kc, 0, 0, &syms) > 0)
					keysym = syms[0];
			}
		} else {
			keysym = xkb_keysym_from_name(key_str, XKB_KEYSYM_CASE_INSENSITIVE);
		}
		if (keysym == XKB_KEY_NoSymbol) {
			lua_pushnil(L);
			lua_pushnil(L);
			return 2;
		}
	} else {
		lua_pushnil(L);
		lua_pushnil(L);
		return 2;
	}

	xkb_keysym_get_name(keysym, keysym_name, sizeof(keysym_name));
	lua_pushstring(L, keysym_name);

	if (xkb_keysym_to_utf8(keysym, utf8, sizeof(utf8)) > 0 && utf8[0]) {
		lua_pushstring(L, utf8);
	} else {
		lua_pushnil(L);
	}

	return 2;
}

/** awesome.xkb_get_group_names() - Get keyboard layout symbols string */
static int
luaA_awesome_xkb_get_group_names(lua_State *L)
{
	const char *symbols = some_xkb_get_group_names();

	if (symbols) {
		lua_pushstring(L, symbols);
	} else {
		const char *layout = globalconf.keyboard.xkb_layout;
		if (layout && *layout) {
			lua_pushfstring(L, "pc+%s", layout);
		} else {
			lua_pushliteral(L, "pc+us");
		}
	}
	return 1;
}

/** awesome.xkb_get_layout_group() - Get current keyboard layout index */
static int
luaA_awesome_xkb_get_layout_group(lua_State *L)
{
	struct xkb_state *state = some_xkb_get_state();
	xkb_layout_index_t group;

	if (!state) {
		lua_pushinteger(L, 0);
		return 1;
	}

	group = xkb_state_serialize_layout(state, XKB_STATE_LAYOUT_EFFECTIVE);
	lua_pushinteger(L, (int)group);
	return 1;
}

/** awesome.xkb_set_layout_group(num) - Switch keyboard layout */
static int
luaA_awesome_xkb_set_layout_group(lua_State *L)
{
	xkb_layout_index_t group = (xkb_layout_index_t)luaL_checkinteger(L, 1);

	if (!some_xkb_set_layout_group(group)) {
		luaL_error(L, "Failed to set keyboard layout group %d", (int)group);
	}

	return 0;
}

/** awesome.register_xproperty() - Stub for AwesomeWM compatibility */
static int
luaA_awesome_register_xproperty(lua_State *L)
{
	luaL_checkstring(L, 1);
	luaL_checkstring(L, 2);
	return 0;
}

/** awesome.pixbuf_to_surface() - Convert GdkPixbuf to cairo surface */
static int
luaA_pixbuf_to_surface(lua_State *L)
{
	GdkPixbuf *pixbuf = (GdkPixbuf *) lua_touserdata(L, 1);
	cairo_surface_t *surface;

	if (!pixbuf) {
		lua_pushnil(L);
		lua_pushliteral(L, "Invalid pixbuf (expected light userdata)");
		return 2;
	}

	surface = draw_surface_from_pixbuf(pixbuf);
	if (!surface) {
		lua_pushnil(L);
		lua_pushliteral(L, "Failed to create cairo surface from pixbuf");
		return 2;
	}

	lua_pushlightuserdata(L, surface);
	return 1;
}

/** Rebuild keyboard keymap with current XKB settings */
static void
rebuild_keyboard_keymap(void)
{
	some_rebuild_keyboard_keymap();
}

/** awesome.sync() - Schedule a flush of pending compositor → client data.
 *
 * Note: previously this called wl_display_flush_clients() synchronously.
 * Lua callers can invoke awesome.sync() from inside a signal emit (e.g. a
 * `request::manage` rule that wants the configure flushed before it does
 * something else), and a synchronous flush in that context can call
 * wl_client_destroy() on a hung-up peer mid-emit and abort wlroots.
 * The flush runs at the next event-loop idle, so
 * it is best-effort: bytes are guaranteed to leave the compositor before
 * the next poll blocks, but not before the call returns to Lua. Lua code
 * that depended on the synchronous semantics needs to defer follow-up
 * work to a `gears.timer.delayed_call` or similar. */
static int
luaA_awesome_sync(lua_State *L)
{
	struct wl_display *display = some_get_display();
	if (display) {
		schedule_flush_clients(display);
	}
	return 0;
}

/** Set a libinput pointer/touchpad setting */
static int
luaA_awesome_set_input_setting(lua_State *L)
{
	const char *key = luaL_checkstring(L, 1);

	if (strcmp(key, "tap_to_click") == 0) {
		globalconf.input.tap_to_click = luaL_checkinteger(L, 2);
	} else if (strcmp(key, "tap_and_drag") == 0) {
		globalconf.input.tap_and_drag = luaL_checkinteger(L, 2);
	} else if (strcmp(key, "drag_lock") == 0) {
		globalconf.input.drag_lock = luaL_checkinteger(L, 2);
	} else if (strcmp(key, "tap_3fg_drag") == 0) {
		globalconf.input.tap_3fg_drag = luaL_checkinteger(L, 2);
	} else if (strcmp(key, "natural_scrolling") == 0) {
		globalconf.input.natural_scrolling = luaL_checkinteger(L, 2);
	} else if (strcmp(key, "disable_while_typing") == 0) {
		globalconf.input.disable_while_typing = luaL_checkinteger(L, 2);
	} else if (strcmp(key, "dwtp") == 0) {
		globalconf.input.dwtp = luaL_checkinteger(L, 2);
	} else if (strcmp(key, "left_handed") == 0) {
		globalconf.input.left_handed = luaL_checkinteger(L, 2);
	} else if (strcmp(key, "middle_button_emulation") == 0) {
		globalconf.input.middle_button_emulation = luaL_checkinteger(L, 2);
	} else if (strcmp(key, "scroll_method") == 0) {
		const char *val = lua_isnil(L, 2) ? NULL : luaL_checkstring(L, 2);
		free(globalconf.input.scroll_method);
		globalconf.input.scroll_method = val ? strdup(val) : NULL;
	} else if (strcmp(key, "scroll_button") == 0) {
		globalconf.input.scroll_button = luaL_checkinteger(L, 2);
	} else if (strcmp(key, "scroll_button_lock") == 0) {
		globalconf.input.scroll_button_lock = luaL_checkinteger(L, 2);
	} else if (strcmp(key, "click_method") == 0) {
		const char *val = lua_isnil(L, 2) ? NULL : luaL_checkstring(L, 2);
		free(globalconf.input.click_method);
		globalconf.input.click_method = val ? strdup(val) : NULL;
	} else if (strcmp(key, "send_events_mode") == 0) {
		const char *val = lua_isnil(L, 2) ? NULL : luaL_checkstring(L, 2);
		free(globalconf.input.send_events_mode);
		globalconf.input.send_events_mode = val ? strdup(val) : NULL;
	} else if (strcmp(key, "accel_profile") == 0) {
		const char *val = lua_isnil(L, 2) ? NULL : luaL_checkstring(L, 2);
		free(globalconf.input.accel_profile);
		globalconf.input.accel_profile = val ? strdup(val) : NULL;
	} else if (strcmp(key, "accel_speed") == 0) {
		globalconf.input.accel_speed = lua_tonumber(L, 2);
		globalconf.input.accel_speed_set = true;
	} else if (strcmp(key, "tap_button_map") == 0) {
		const char *val = lua_isnil(L, 2) ? NULL : luaL_checkstring(L, 2);
		free(globalconf.input.tap_button_map);
		globalconf.input.tap_button_map = val ? strdup(val) : NULL;
	} else if (strcmp(key, "clickfinger_button_map") == 0) {
		const char *val = lua_isnil(L, 2) ? NULL : luaL_checkstring(L, 2);
		free(globalconf.input.clickfinger_button_map);
		globalconf.input.clickfinger_button_map = val ? strdup(val) : NULL;
	} else {
		return luaL_error(L, "Unknown input setting: %s", key);
	}

	apply_input_settings_to_all_devices();
	return 0;
}

/** Free all input rules and reset the count */
static void
input_rules_free(void)
{
	for (int i = 0; i < globalconf.input_rules_count; i++) {
		InputRule *r = &globalconf.input_rules[i];
		free(r->type);
		free(r->name);
		free(r->properties.scroll_method);
		free(r->properties.click_method);
		free(r->properties.clickfinger_button_map);
		free(r->properties.send_events_mode);
		free(r->properties.accel_profile);
		free(r->properties.tap_button_map);
		free(r->properties.tool_mode);
		for (int j = 0; j < r->properties.map_to_output_count; j++)
			free(r->properties.map_to_output_list[j]);
		free(r->properties.map_to_output_list);
	}
	free(globalconf.input_rules);
	globalconf.input_rules = NULL;
	globalconf.input_rules_count = 0;
}

/** Initialize an InputSettings struct with "not set" sentinel values */
static void
input_settings_init_unset(InputSettings *s)
{
	s->tap_to_click = -2;
	s->tap_and_drag = -2;
	s->drag_lock = -2;
	s->tap_3fg_drag = -2;
	s->natural_scrolling = -2;
	s->disable_while_typing = -2;
	s->dwtp = -2;
	s->left_handed = -2;
	s->middle_button_emulation = -2;
	s->scroll_method = NULL;
	s->scroll_button = -2;
	s->scroll_button_lock = -2;
	s->click_method = NULL;
	s->clickfinger_button_map = NULL;
	s->send_events_mode = NULL;
	s->accel_profile = NULL;
	s->accel_speed = 0.0;
	s->tap_button_map = NULL;
	s->accel_speed_set = false;
	s->tool_mode = NULL;
	s->emulate_pointer = -2;
	s->map_to_output_list = NULL;
	s->map_to_output_count = 0;
	s->map_from_region_set = false;
	s->map_from_region_x1 = 0.0;
	s->map_from_region_y1 = 0.0;
	s->map_from_region_x2 = 0.0;
	s->map_from_region_y2 = 0.0;
	s->map_to_region_set = false;
	s->map_to_region_x1 = 0.0;
	s->map_to_region_y1 = 0.0;
	s->map_to_region_x2 = 0.0;
	s->map_to_region_y2 = 0.0;
}

/** Read an optional int field from a Lua table on the stack.
 * Returns the value if present, or the default sentinel if absent. */
static int
input_rule_get_int(lua_State *L, int idx, const char *field, int sentinel)
{
	int result = sentinel;
	lua_getfield(L, idx, field);
	if (!lua_isnil(L, -1))
		result = lua_tointeger(L, -1);
	lua_pop(L, 1);
	return result;
}

/** Read an optional string field from a Lua table, returning strdup'd copy or NULL. */
static char *
input_rule_get_string(lua_State *L, int idx, const char *field)
{
	char *result = NULL;
	lua_getfield(L, idx, field);
	if (lua_isstring(L, -1))
		result = strdup(lua_tostring(L, -1));
	lua_pop(L, 1);
	return result;
}

/** Read and validate optional tool mode from a Lua table.
 * Returns strdup'd value or NULL if field is absent. */
static char *
input_rule_get_tool_mode(lua_State *L, int idx, const char *field)
{
	char *result = NULL;
	const char *val;

	lua_getfield(L, idx, field);
	if (!lua_isnil(L, -1)) {
		val = luaL_checkstring(L, -1);
		if (strcmp(val, "absolute") != 0 && strcmp(val, "relative") != 0) {
			lua_pop(L, 1);
			luaL_error(L,
				"awful.input.rules: invalid properties.%s '%s' (expected 'absolute' or 'relative')",
				field, val);
			return NULL;
		}
		result = strdup(val);
	}
	lua_pop(L, 1);
	return result;
}

/* Parses "NxM" into out_x/out_y. Special-cases a "0x" prefix the same way
 * sway's own map_from_region parser does (sway/commands/input/map_from_region.c):
 * strtod()/scanf's %f also accept C99 hex-float syntax, and glibc treats a
 * bare "0x..." (no required 'p' exponent) as a complete hex-float literal -
 * so a plain %lf silently swallows the "0x" of e.g. "0x0" as a hex-float
 * lead-in instead of stopping at the intended 'x' separator, corrupting any
 * region string whose first coordinate is 0 (the natural top-left corner,
 * so the single most common value anyone would type). */
static bool
parse_coord_pair(const char *str, double *out_x, double *out_y)
{
	char *end;
	const char *y_start;

	if (str[0] == '0' && str[1] == 'x') {
		*out_x = 0;
		end = (char *)str + 1;
	} else {
		*out_x = strtod(str, &end);
		if (end == str)
			return false;
	}
	if (*end != 'x')
		return false;

	y_start = end + 1;
	*out_y = strtod(y_start, &end);
	return end != y_start && *end == '\0';
}

/** Read and parse an optional two-corner region field from a Lua table.
 * Used for both map_from_region (tablet-space, normalized/mm) and
 * map_to_region (output-layout pixels) - the field itself carries no
 * semantics here, just two corner points. Accepts either:
 * - string: "X1xY1 X2xY2"
 * - table: { x1 = <number>, y1 = <number>, x2 = <number>, y2 = <number> }
 */
static void
input_rule_get_region(lua_State *L, int idx, const char *field,
		bool *set, double *x1, double *y1, double *x2, double *y2)
{
	*set = false;

	lua_getfield(L, idx, field);
	if (lua_isnil(L, -1)) {
		lua_pop(L, 1);
		return;
	}

	if (lua_isstring(L, -1)) {
		const char *raw = lua_tostring(L, -1);
		char first[64], second[64];
		double sx1, sy1, sx2, sy2;
		bool ok = sscanf(raw, "%63s %63s", first, second) == 2
			&& parse_coord_pair(first, &sx1, &sy1)
			&& parse_coord_pair(second, &sx2, &sy2);
		if (!ok) {
			lua_pop(L, 1);
			luaL_error(L,
				"awful.input.rules: invalid properties.%s '%s' (expected 'X1xY1 X2xY2')",
				field, raw);
			return;
		}
		*x1 = sx1;
		*y1 = sy1;
		*x2 = sx2;
		*y2 = sy2;
		*set = true;
		lua_pop(L, 1);
		return;
	}

	if (lua_istable(L, -1)) {
		double sx1, sy1, sx2, sy2;

		lua_getfield(L, -1, "x1");
		sx1 = luaL_checknumber(L, -1);
		lua_pop(L, 1);

		lua_getfield(L, -1, "y1");
		sy1 = luaL_checknumber(L, -1);
		lua_pop(L, 1);

		lua_getfield(L, -1, "x2");
		sx2 = luaL_checknumber(L, -1);
		lua_pop(L, 1);

		lua_getfield(L, -1, "y2");
		sy2 = luaL_checknumber(L, -1);
		lua_pop(L, 1);

		*x1 = sx1;
		*y1 = sy1;
		*x2 = sx2;
		*y2 = sy2;
		*set = true;
		lua_pop(L, 1);
		return;
	}

	lua_pop(L, 1);
	luaL_error(L,
		"awful.input.rules: invalid properties.%s type (expected string or table)",
		field);
}

/** Read the optional map_to_output field from a Lua table.
 * Accepts either a single string or an ordered array of strings, tried in
 * order with the first connected candidate winning. Returns a newly
 * allocated array of strdup'd strings via *out_list (NULL if the field is
 * absent), with element count via *out_count. */
static void
input_rule_get_map_to_output(lua_State *L, int idx, const char *field,
		char ***out_list, int *out_count)
{
	*out_list = NULL;
	*out_count = 0;

	lua_getfield(L, idx, field);
	if (lua_isnil(L, -1)) {
		lua_pop(L, 1);
		return;
	}

	if (lua_isstring(L, -1)) {
		char **list = calloc(1, sizeof(char *));
		list[0] = strdup(lua_tostring(L, -1));
		*out_list = list;
		*out_count = 1;
		lua_pop(L, 1);
		return;
	}

	if (lua_istable(L, -1)) {
		int n = luaA_rawlen(L, -1);
		char **list;

		if (n == 0) {
			lua_pop(L, 1);
			return;
		}

		list = calloc(n, sizeof(char *));
		for (int i = 0; i < n; i++) {
			lua_rawgeti(L, -1, i + 1);
			if (!lua_isstring(L, -1)) {
				lua_pop(L, 2);
				for (int j = 0; j < i; j++)
					free(list[j]);
				free(list);
				luaL_error(L,
					"awful.input.rules: invalid properties.%s[%d] (expected string)",
					field, i + 1);
				return;
			}
			list[i] = strdup(lua_tostring(L, -1));
			lua_pop(L, 1);
		}

		*out_list = list;
		*out_count = n;
		lua_pop(L, 1);
		return;
	}

	lua_pop(L, 1);
	luaL_error(L,
		"awful.input.rules: invalid properties.%s type (expected string or array of strings)",
		field);
}

/** Set input rules from Lua.
 * Expects a table of { rule = { type=..., name=... }, properties = { ... } } entries.
 * \param L Lua state. Stack: [1] = rules table (array).
 */
static int
luaA_awesome_set_input_rules(lua_State *L)
{
	luaL_checktype(L, 1, LUA_TTABLE);

	/* Free old rules */
	input_rules_free();

	int count = luaA_rawlen(L, 1);
	if (count == 0) {
		apply_input_settings_to_all_devices();
		return 0;
	}

	globalconf.input_rules = calloc(count, sizeof(InputRule));
	if (!globalconf.input_rules)
		return luaL_error(L, "Failed to allocate input rules");
	globalconf.input_rules_count = count;

	for (int i = 1; i <= count; i++) {
		InputRule *r = &globalconf.input_rules[i - 1];
		input_settings_init_unset(&r->properties);

		lua_rawgeti(L, 1, i);  /* rules[i] */
		if (!lua_istable(L, -1)) {
			lua_pop(L, 1);
			continue;
		}

		/* Parse rule = { type = ..., name = ... } */
		lua_getfield(L, -1, "rule");
		if (lua_istable(L, -1)) {
			r->type = input_rule_get_string(L, -1, "type");
			r->name = input_rule_get_string(L, -1, "name");
		}
		lua_pop(L, 1);  /* pop rule */

		/* Parse properties = { natural_scrolling = 1, ... } */
		lua_getfield(L, -1, "properties");
		if (lua_istable(L, -1)) {
			int pidx = lua_gettop(L);
			InputSettings *p = &r->properties;

			p->tap_to_click = input_rule_get_int(L, pidx, "tap_to_click", -2);
			p->tap_and_drag = input_rule_get_int(L, pidx, "tap_and_drag", -2);
			p->drag_lock = input_rule_get_int(L, pidx, "drag_lock", -2);
			p->tap_3fg_drag = input_rule_get_int(L, pidx, "tap_3fg_drag", -2);
			p->natural_scrolling = input_rule_get_int(L, pidx, "natural_scrolling", -2);
			p->disable_while_typing = input_rule_get_int(L, pidx, "disable_while_typing", -2);
			p->dwtp = input_rule_get_int(L, pidx, "dwtp", -2);
			p->left_handed = input_rule_get_int(L, pidx, "left_handed", -2);
			p->middle_button_emulation = input_rule_get_int(L, pidx, "middle_button_emulation", -2);
			p->scroll_button = input_rule_get_int(L, pidx, "scroll_button", -2);
			p->scroll_button_lock = input_rule_get_int(L, pidx, "scroll_button_lock", -2);
			p->emulate_pointer = input_rule_get_int(L, pidx, "emulate_pointer", -2);

			p->scroll_method = input_rule_get_string(L, pidx, "scroll_method");
			p->click_method = input_rule_get_string(L, pidx, "click_method");
			p->clickfinger_button_map = input_rule_get_string(L, pidx, "clickfinger_button_map");
			p->send_events_mode = input_rule_get_string(L, pidx, "send_events_mode");
			p->accel_profile = input_rule_get_string(L, pidx, "accel_profile");
			p->tap_button_map = input_rule_get_string(L, pidx, "tap_button_map");
			p->tool_mode = input_rule_get_tool_mode(L, pidx, "tool_mode");
			input_rule_get_map_to_output(L, pidx, "map_to_output",
				&p->map_to_output_list, &p->map_to_output_count);
			input_rule_get_region(L, pidx, "map_from_region",
				&p->map_from_region_set,
				&p->map_from_region_x1,
				&p->map_from_region_y1,
				&p->map_from_region_x2,
				&p->map_from_region_y2);
			input_rule_get_region(L, pidx, "map_to_region",
				&p->map_to_region_set,
				&p->map_to_region_x1,
				&p->map_to_region_y1,
				&p->map_to_region_x2,
				&p->map_to_region_y2);

			lua_getfield(L, pidx, "accel_speed");
			if (!lua_isnil(L, -1)) {
				p->accel_speed = lua_tonumber(L, -1);
				p->accel_speed_set = true;
			}
			lua_pop(L, 1);
		}
		lua_pop(L, 1);  /* pop properties */

		lua_pop(L, 1);  /* pop rules[i] */
	}

	apply_input_settings_to_all_devices();
	return 0;
}

/** Set a keyboard setting */
static int
luaA_awesome_set_keyboard_setting(lua_State *L)
{
	const char *key = luaL_checkstring(L, 1);

	if (strcmp(key, "keyboard_repeat_rate") == 0) {
		globalconf.keyboard.repeat_rate = luaL_checkinteger(L, 2);
		some_apply_keyboard_repeat_info();
	} else if (strcmp(key, "keyboard_repeat_delay") == 0) {
		globalconf.keyboard.repeat_delay = luaL_checkinteger(L, 2);
		some_apply_keyboard_repeat_info();
	} else if (strcmp(key, "xkb_layout") == 0) {
		const char *val = lua_isnil(L, 2) ? "" : luaL_checkstring(L, 2);
		free(globalconf.keyboard.xkb_layout);
		globalconf.keyboard.xkb_layout = strdup(val);
		rebuild_keyboard_keymap();
	} else if (strcmp(key, "xkb_variant") == 0) {
		const char *val = lua_isnil(L, 2) ? "" : luaL_checkstring(L, 2);
		free(globalconf.keyboard.xkb_variant);
		globalconf.keyboard.xkb_variant = strdup(val);
		rebuild_keyboard_keymap();
	} else if (strcmp(key, "xkb_options") == 0) {
		const char *val = lua_isnil(L, 2) ? "" : luaL_checkstring(L, 2);
		free(globalconf.keyboard.xkb_options);
		globalconf.keyboard.xkb_options = strdup(val);
		rebuild_keyboard_keymap();
	} else if (strcmp(key, "xkb_model") == 0) {
		const char *val = lua_isnil(L, 2) ? "" : luaL_checkstring(L, 2);
		free(globalconf.keyboard.xkb_model);
		globalconf.keyboard.xkb_model = strdup(val);
		rebuild_keyboard_keymap();
	} else if (strcmp(key, "xkb_rules") == 0) {
		const char *val = lua_isnil(L, 2) ? "" : luaL_checkstring(L, 2);
		free(globalconf.keyboard.xkb_rules);
		globalconf.keyboard.xkb_rules = strdup(val);
		rebuild_keyboard_keymap();
	} else if (strcmp(key, "numlock") == 0) {
		some_set_numlock(lua_toboolean(L, 2));
	} else {
		return luaL_error(L, "Unknown keyboard setting: %s", key);
	}

	return 0;
}

/** Set the preferred size for client icons */
static int
luaA_awesome_set_preferred_icon_size(lua_State *L)
{
	lua_Integer size = luaL_checkinteger(L, 1);
	if (size < 0 || (uint64_t)size > UINT32_MAX) {
		return luaL_error(L, "icon size must be between 0 and %u", UINT32_MAX);
	}
	globalconf.preferred_icon_size = (uint32_t)size;
	return 0;
}

/** awesome._test_add_output: Add a headless output for integration testing.
 * Triggers the real createmon() → updatemons() code path.
 * \param width Output width in pixels
 * \param height Output height in pixels
 * \return Output name string
 */
static int
luaA_awesome_test_add_output(lua_State *L)
{
	unsigned int width = (unsigned int)luaL_checkinteger(L, 1);
	unsigned int height = (unsigned int)luaL_checkinteger(L, 2);

	const char *name = some_test_add_output(width, height);
	if (!name)
		return luaL_error(L, "Failed to add headless output "
			"(requires headless or multi backend)");

	lua_pushstring(L, name);
	return 1;
}

#ifdef TEST_PAM
static int luaA_awesome_test_clay_capacity(lua_State *L)
{
    int capacity = luaL_checkinteger(L, 1);
    int failures = luaL_optinteger(L, 2, 0);
    luaL_argcheck(L, capacity >= 64 && capacity <= CLAY_ELEMENTS_MAX, 1, "capacity outside test range");
    luaL_argcheck(L, failures >= 0, 2, "negative failure count");
    declare_test_capacity(capacity, failures);
    return 0;
}

static int luaA_awesome_test_clay_failure(lua_State *L)
{
    screen_t *s = luaA_checkscreen(L, 1);
    int elements = luaL_checkinteger(L, 2);
    luaL_argcheck(L, elements >= 0 && elements <= 2 * CLAY_ELEMENTS_MAX, 2, "invalid failure injection");
    declare_test_failure(s->monitor->declare, elements);
    return 0;
}
#endif

static int
luaA_awesome_clay_dirty(lua_State *L)
{
    declare_mark_all_dirty();
    return 0;
}

/* beautiful calls this when an animation key of the theme changes. */
static int
luaA_awesome_animation_theme_changed(lua_State *L)
{
    drawin_animation_theme_changed();
    return 0;
}

/** awesome._test_redeclare: run the frame for every output now and report
 * the draw mutations that took. Nothing else having changed between two
 * calls, the second must return 0 (see tests/test-declare-zero-mutations.lua).
 * \return Number of draw mutations
 */
static int
luaA_awesome_test_redeclare(lua_State *L)
{
	Monitor *m;
	int mutations = 0, n;

	declare_mark_all_dirty();
	wl_list_for_each(m, some_get_monitors(), link) {
		if (!m->declare || !m->wlr_output->enabled)
			continue;
		n = declare_output_frame(m->declare, m);
		if (n > 0)
			mutations += n;
	}
	lua_pushinteger(L, mutations);
	return 1;
}

/** The draw order of a screen's windows, wiboxes and layer surfaces,
 * bottom to top.
 * Reads the screen's completed command order, so a test can assert stacking
 * directly instead of inferring it from attributes
 * (see tests/test-declare-order.lua).
 * \param screen The screen to read.
 * \return Array of the objects drawn, bottom first.
 */
static int
luaA_awesome_test_declare_order(lua_State *L)
{
	enum { ORDER_CAP = 256 };
	screen_t *s = luaA_checkscreen(L, 1);
	void *objects[ORDER_CAP];
	int n;

	/* A screen with no monitor draws nothing. Report that as an empty
	 * order, not nil: the caller iterates the result. */
	if (!s->monitor || !s->monitor->declare) {
		lua_createtable(L, 0, 0);
		return 1;
	}
	n = declare_output_order(s->monitor->declare, objects,
		ORDER_CAP);
	lua_createtable(L, n, 0);
	for (int i = 0; i < n; i++) {
		luaA_object_push(L, objects[i]);
		lua_rawseti(L, -2, i + 1);
	}
	return 1;
}

static int
luaA_awesome_test_node_id(lua_State *L)
{
	client_t *c = luaA_toudata(L, 1, &client_class);
	drawin_t *d = luaA_todrawin(L, 1);
	screen_t *s = luaA_toscreen(L, 1);
	struct node *n = c ? c->node : d ? d->node : s ? s->node : NULL;
	if (!n)
		return luaL_error(L, "expected a client, drawin or screen with a node");
	lua_pushinteger(L, n->id);
	if (c) {
		if (c->surface_node)
			lua_pushinteger(L, c->surface_node->id);
		else
			lua_pushnil(L);
		return 2;
	}
	return 1;
}

static int
luaA_awesome_test_node_solved(lua_State *L)
{
	client_t *c = luaA_toudata(L, 1, &client_class);
	drawin_t *d = luaA_todrawin(L, 1);
	screen_t *s = luaA_toscreen(L, 1);
	struct node *n = c ? c->node : d ? d->node : s ? s->node : NULL;
	if (!n)
		return luaL_error(L, "expected a client, drawin or screen with a node");
	lua_pushinteger(L, n->solved.x);
	lua_pushinteger(L, n->solved.y);
	lua_pushinteger(L, n->solved.width);
	lua_pushinteger(L, n->solved.height);
	return 4;
}

/** The boxes Clay solves for a drawin's converted widget tree, outermost
 * first, drawin-local.
 * What the last frame solved (see tests/test-clay-widget-layouts.lua).
 * Empty for a drawin whose widget tree did not convert.
 * \param drawin The drawin to solve.
 * \return Array of { x, y, width, height } tables.
 */
static int
luaA_awesome_test_widget_boxes(lua_State *L)
{
	drawin_t *d = luaA_todrawin(L, 1);
	int boxes[WIDGET_NODES_MAX][4];
	struct widget_host host;
	bool found = d ? drawin_widget_host(d, &host)
		: drawable_widget_host(luaA_checkudata(L, 1, &drawable_class), &host);
	int n = found ? declare_widget_boxes(&host, boxes) : 0;

	lua_createtable(L, n, 0);
	for (int i = 0; i < n; i++) {
		static const char *keys[] = { "x", "y", "width", "height" };

		lua_createtable(L, 0, 4);
		for (int k = 0; k < 4; k++) {
			lua_pushinteger(L, boxes[i][k]);
			lua_setfield(L, -2, keys[k]);
		}
		lua_rawseti(L, -2, i + 1);
	}
	return 1;
}

/** Intern a Pango font description for a converted textbox, and answer the
 * id its text element declares as fontId (render_text.h). Nil for a
 * description the font table refuses, which keeps that textbox drawing
 * itself.
 * \param desc The description, with an absolute size or none.
 * \return The font id, or nil.
 */
static int
luaA_awesome_clay_font(lua_State *L)
{
	int32_t id = render_font_intern(luaL_checkstring(L, 1));

	if (id < 0)
		lua_pushnil(L);
	else
		lua_pushinteger(L, id);
	return 1;
}

/** Measure a text run in an interned font as a text element on a screen's
 * output fits to when nothing bounds its width.
 * \param font The id from _clay_font.
 * \param text The run, markup already removed.
 * \param s The screen.
 * \return The width and height, or nil when the output has no context.
 */
static int
luaA_awesome_clay_measure(lua_State *L)
{
	size_t len;
	int32_t font = luaL_checkinteger(L, 1);
	const char *text = luaL_checklstring(L, 2, &len);
	screen_t *s = luaA_checkscreen(L, 3);
	float width, height;

	if (!declare_measure_text(luaA_monitor_get_by_screen(L, s), font, text, len,
			&width, &height))
		return 0;
	lua_pushnumber(L, width);
	lua_pushnumber(L, height);
	return 2;
}

/** Raw bytes of an image surface box, for tests that compare pixels: the
 * rows, each width * 4 bytes, in cairo's own byte order. Plain Lua has no
 * ffi to read them.
 * \param native The surface's _native pointer.
 * \param x, y, width, height The box, inside the surface.
 * \return The bytes as one string.
 */
static int
luaA_awesome_surface_pixels(lua_State *L)
{
	cairo_surface_t *surface = lua_touserdata(L, 1);
	int x = luaL_checkinteger(L, 2), y = luaL_checkinteger(L, 3);
	int width = luaL_checkinteger(L, 4), height = luaL_checkinteger(L, 5);
	cairo_format_t format;
	const unsigned char *data;
	int stride;
	luaL_Buffer b;

	if (!surface || cairo_surface_get_type(surface) != CAIRO_SURFACE_TYPE_IMAGE)
		return luaL_error(L, "not an image surface");
	format = cairo_image_surface_get_format(surface);
	if (format != CAIRO_FORMAT_ARGB32 && format != CAIRO_FORMAT_RGB24)
		return luaL_error(L, "not a 32-bit surface");
	if (x < 0 || y < 0 || width < 0 || height < 0
			|| x + width > cairo_image_surface_get_width(surface)
			|| y + height > cairo_image_surface_get_height(surface))
		return luaL_error(L, "box outside the surface");
	cairo_surface_flush(surface);
	data = cairo_image_surface_get_data(surface);
	stride = cairo_image_surface_get_stride(surface);
	luaL_buffinit(L, &b);
	for (int row = y; row < y + height; row++)
		luaL_addlstring(&b, (const char *)data + row * stride + x * 4, width * 4);
	luaL_pushresult(&b);
	return 1;
}

/** Append a cairo context's current path to a Clay shape ops table: each
 * element's cairo_path_data_type_t, then its points offset by (dx, dy).
 * lgi's cairo.Path iteration costs tens of microseconds per element.
 * \param native The context's _native pointer.
 * \param ops The table to append to.
 * \param dx, dy The offset, default 0.
 */
static int
luaA_awesome_path_ops(lua_State *L)
{
	cairo_t *cr = lua_touserdata(L, 1);
	double dx = luaL_optnumber(L, 3, 0), dy = luaL_optnumber(L, 4, 0);
	cairo_path_t *path;
	int n;

	if (!cr)
		return luaL_error(L, "not a cairo context");
	luaL_checktype(L, 2, LUA_TTABLE);
	path = cairo_copy_path(cr);
	if (path->status != CAIRO_STATUS_SUCCESS) {
		cairo_status_t status = path->status;
		cairo_path_destroy(path);
		return luaL_error(L, "%s", cairo_status_to_string(status));
	}
	n = luaA_rawlen(L, 2);
	for (int i = 0; i < path->num_data; i += path->data[i].header.length) {
		const cairo_path_data_t *d = &path->data[i];
		int points = d->header.type == CAIRO_PATH_CURVE_TO ? 3
			: d->header.type == CAIRO_PATH_CLOSE_PATH ? 0 : 1;
		lua_pushinteger(L, d->header.type);
		lua_rawseti(L, 2, ++n);
		for (int p = 1; p <= points; p++) {
			lua_pushnumber(L, d[p].point.x + dx);
			lua_rawseti(L, 2, ++n);
			lua_pushnumber(L, d[p].point.y + dy);
			lua_rawseti(L, 2, ++n);
		}
	}
	cairo_path_destroy(path);
	return 0;
}

/** Style the Clay debug inspector (declare.h), for somewm.inspector: a
 * table of six colors as {r, g, b, a} in 0-255 under bg, bg_alt, border,
 * fg, bg_selected and highlight, the panel width, and the font for entry 0
 * of the font table, all required. Process-global; every screen showing
 * the panel re-solves.
 * \param style The style table.
 * \return Nil, or the reason the font was refused.
 */
static int
luaA_awesome_inspector_style(lua_State *L)
{
	static const char *const keys[] = {
		"bg", "bg_alt", "border", "fg", "bg_selected", "highlight" };
	struct declare_inspector_style style;
	int err;

	luaL_checktype(L, 1, LUA_TTABLE);
	for (size_t i = 0; i < countof(keys); i++) {
		lua_getfield(L, 1, keys[i]);
		if (!lua_istable(L, -1))
			return luaL_error(L, "inspector style: %s is not a color", keys[i]);
		for (int c = 0; c < 4; c++) {
			lua_rawgeti(L, -1, c + 1);
			style.colors[i][c] = (float)luaL_checknumber(L, -1);
			lua_pop(L, 1);
		}
		lua_pop(L, 1);
	}
	lua_getfield(L, 1, "width");
	style.width = (float)luaL_checknumber(L, -1);
	lua_getfield(L, 1, "font");
	err = declare_inspector_style(&style, luaL_checkstring(L, -1));
	if (err == RENDER_FONT_ERR_SIZE)
		lua_pushliteral(L, "carries a point size, name one in px");
	else
		lua_pushnil(L);
	return 1;
}

/** The solved Clay tree of every screen, or of one screen, as text.
 * Backs `somewm-client clay tree`: reads back what the last reconcile
 * retained (declare.h), so it reports the frame the output drew rather than
 * solving again.
 * \param screen Optional screen to report; every output when absent.
 * \return The dump.
 */
static int
luaA_awesome_clay_tree(lua_State *L)
{
	Monitor *m = NULL;
	char *dump;

	if (!lua_isnoneornil(L, 1)) {
		screen_t *s = luaA_checkscreen(L, 1);

		m = luaA_monitor_get_by_screen(L, s);
		if (!m) {
			lua_pushliteral(L, "");
			return 1;
		}
	}
	dump = declare_dump(m);
	lua_pushstring(L, dump);
	p_delete(&dump);
	return 1;
}

/* awesome._memory_stats(): the table somewm.memory.stats() returns. Reads
 * existing totals only. rss_bytes and malloc are absent when the platform
 * cannot answer. */
static int
luaA_awesome_memory_stats(lua_State *L)
{
	size_t raster_bytes, arena_bytes, wallpaper_bytes = 0;
	unsigned long size, resident;
	cairo_surface_t *wallpaper = globalconf.wallpaper;
	FILE *statm;

	lua_createtable(L, 0, 6);

	statm = fopen("/proc/self/statm", "r");
	if (statm) {
		if (fscanf(statm, "%lu %lu", &size, &resident) == 2) {
			lua_pushinteger(L, (lua_Integer)((size_t)resident
				* (size_t)sysconf(_SC_PAGESIZE)));
			lua_setfield(L, -2, "rss_bytes");
		}
		fclose(statm);
	}

	/* No collection runs here: the count is the heap as the caller left it. */
	lua_pushinteger(L, (lua_Integer)lua_gc(L, LUA_GCCOUNT, 0) * 1024
		+ (lua_Integer)lua_gc(L, LUA_GCCOUNTB, 0));
	lua_setfield(L, -2, "lua_bytes");

	declare_memory(&raster_bytes, &arena_bytes);
	lua_pushinteger(L, (lua_Integer)raster_bytes);
	lua_setfield(L, -2, "raster_bytes");
	lua_pushinteger(L, (lua_Integer)arena_bytes);
	lua_setfield(L, -2, "arena_bytes");

	if (wallpaper && cairo_surface_status(wallpaper) == CAIRO_STATUS_SUCCESS
	    && cairo_surface_get_type(wallpaper) == CAIRO_SURFACE_TYPE_IMAGE)
		wallpaper_bytes = (size_t)cairo_image_surface_get_stride(wallpaper)
			* (size_t)cairo_image_surface_get_height(wallpaper);
	lua_pushinteger(L, (lua_Integer)wallpaper_bytes);
	lua_setfield(L, -2, "wallpaper_bytes");

#ifdef HAVE_MALLINFO2
	/* glibc reports its main arena only: allocations other threads make
	 * in their own arenas are not counted. */
	struct mallinfo2 mi = mallinfo2();
	lua_createtable(L, 0, 2);
	lua_pushinteger(L, (lua_Integer)(mi.uordblks + mi.hblkhd));
	lua_setfield(L, -2, "used_bytes");
	lua_pushinteger(L, (lua_Integer)mi.fordblks);
	lua_setfield(L, -2, "free_bytes");
	lua_setfield(L, -2, "malloc");
#endif
	return 1;
}

static int
luaA_awesome_clay_scroll_get(lua_State *L)
{
    screen_t *s = luaA_checkscreen(L, 1);
    Clay_ElementId id = { .id = luaL_checkinteger(L, 2) };
    Clay_Context *context = s->monitor ? declare_output_context(s->monitor->declare) : NULL;

    if (context) {
        Clay_Context *previous = Clay_GetCurrentContext();
        Clay_SetCurrentContext(context);
        Clay_ScrollContainerData data = Clay_GetScrollContainerData(id);
        Clay_SetCurrentContext(previous);
        if (data.found) {
            lua_pushnumber(L, data.scrollPosition->x);
            lua_pushnumber(L, data.scrollPosition->y);
            lua_pushnumber(L, data.contentDimensions.width);
            lua_pushnumber(L, data.contentDimensions.height);
            lua_pushnumber(L, data.scrollContainerDimensions.width);
            lua_pushnumber(L, data.scrollContainerDimensions.height);
            return 6;
        }
    }
    return 0;
}

static int
luaA_awesome_clay_scroll_set(lua_State *L)
{
    screen_t *s = luaA_checkscreen(L, 1);
    Clay_ElementId id = { .id = luaL_checkinteger(L, 2) };
    float x = luaL_checknumber(L, 3), y = luaL_checknumber(L, 4);
    Clay_Context *context = s->monitor ? declare_output_context(s->monitor->declare) : NULL;

    if (context) {
        Clay_Context *previous = Clay_GetCurrentContext();
        Clay_SetCurrentContext(context);
        clay_scroll_set(id, x, y);
        Clay_SetCurrentContext(previous);
        declare_output_mark_dirty(s->monitor->declare);
    }
    return 0;
}

/** Reload shadow settings from beautiful theme.
 * Call this after changing beautiful.shadow_* values to apply them.
 * Refreshes the styles read by the shadow draw pass.
 */
static int
luaA_awesome_shadow_reload(lua_State *L)
{
	/* Reload config from beautiful */
	shadow_load_beautiful_defaults(L);

	declare_mark_all_dirty();

	return 0;
}

/* ==========================================================================
 * Lock API Methods
 * ========================================================================== */

/** awesome.lock() - Lock the session
 * Emits "lock::activate" signal with source="user"
 * Resets authenticated to false
 * Routes input exclusively to lock surface
 */
static int
luaA_awesome_lock(lua_State *L)
{
	if (lua_locked) {
		/* Already locked, do nothing */
		lua_pushboolean(L, 1);
		return 1;
	}

	/* Refuse to lock without a registered lock surface.
	 * Locking without a surface leaves the user with no way to authenticate
	 * and no recovery path (VT switch is also blocked). */
	if (!lua_lock_surface) {
		fprintf(stderr, "somewm: lock() called without a registered lock surface, refusing to lock\n");
		lua_pushboolean(L, 0);
		return 1;
	}

	/* Refuse to lock if ext-session-lock is active.
	 * Two independent lock mechanisms competing causes undefined behavior. */
	if (some_is_ext_session_locked()) {
		fprintf(stderr, "somewm: lock() called while ext-session-lock is active, refusing\n");
		lua_pushboolean(L, 0);
		return 1;
	}

	lua_locked = 1;
	lua_authenticated = 0;  /* Reset auth on new lock */
	lua_auth_message[0] = '\0';

	/* Activate lock in compositor (input routing, layer changes) */
	some_activate_lua_lock();

	/* Emit lock::activate signal with source="user" */
	lua_pushliteral(L, "user");
	luaA_emit_signal_global_with_stack(L, "lock::activate", 1);

	lua_pushboolean(L, 1);
	return 1;
}

/** awesome.unlock() - Unlock the session
 * ONLY succeeds if authenticated=true (C-enforced security)
 * Returns: boolean (true if unlocked, false if auth required)
 */
static int
luaA_awesome_unlock(lua_State *L)
{
	if (!lua_locked) {
		/* Not locked, trivially "unlocked" */
		lua_pushboolean(L, 1);
		return 1;
	}

	if (!lua_authenticated) {
		/* Auth required - refuse to unlock */
		lua_pushboolean(L, 0);
		return 1;
	}

	/* Clear lock state BEFORE deactivating so focusclient() works */
	lua_locked = 0;
	lua_authenticated = 0;

	/* Deactivate lock in compositor (restores focus) */
	some_deactivate_lua_lock();

	/* Emit lock::deactivate signal */
	luaA_emit_signal_global("lock::deactivate");

	lua_pushboolean(L, 1);
	return 1;
}

/** Resolve a drawin from either a drawin directly or a wibox table with a
 * .drawin field. Returns NULL if the argument is neither. */
static drawin_t *
resolve_drawin_arg(lua_State *L, int arg)
{
	drawin_t *d = luaA_todrawin(L, arg);
	if (!d && lua_istable(L, arg)) {
		lua_getfield(L, arg, "drawin");
		if (!lua_isnil(L, -1))
			d = luaA_todrawin(L, -1);
		lua_pop(L, 1);
	}
	return d;
}

/** awesome.set_lock_surface(wibox) - Register the interactive lock surface.
 * When locked, only this surface (and registered covers) receive input.
 * Accepts either a drawin directly or a wibox table (which has a .drawin field).
 */
static int
luaA_awesome_set_lock_surface(lua_State *L)
{
	int arg = 1;
	drawin_t *d = resolve_drawin_arg(L, arg);

	if (!d) {
		return luaL_error(L, "expected drawin or wibox, got %s",
		                  luaL_typename(L, arg));
	}

	drawin_t *previous = lua_lock_surface;
	int previous_ref = lua_lock_surface_ref;
	lua_pushvalue(L, arg);
	lua_lock_surface_ref = luaL_ref(L, LUA_REGISTRYINDEX);
	lua_lock_surface = d;
	if (previous && previous != d) drawin_update_layer(previous);
	drawin_update_layer(d);
	if (previous_ref != LUA_NOREF) luaL_unref(L, LUA_REGISTRYINDEX, previous_ref);

	return 0;
}

/** awesome.clear_lock_surface() - Unregister the lock surface */
static int
luaA_awesome_clear_lock_surface(lua_State *L)
{
	drawin_t *previous = lua_lock_surface;
	lua_lock_surface = NULL;
	if (previous) drawin_update_layer(previous);
	if (lua_lock_surface_ref != LUA_NOREF) {
		luaL_unref(L, LUA_REGISTRYINDEX, lua_lock_surface_ref);
		lua_lock_surface_ref = LUA_NOREF;
	}
	return 0;
}

/** Remove a lock cover at the given index and shift remaining entries down. */
static void
remove_lock_cover_at(lua_State *L, int idx)
{
	drawin_t *removed = lua_lock_covers[idx];
	int ref = lua_lock_cover_refs[idx];
	for (int j = idx; j < lua_lock_cover_count - 1; j++) {
		lua_lock_covers[j] = lua_lock_covers[j + 1];
		lua_lock_cover_refs[j] = lua_lock_cover_refs[j + 1];
	}
	lua_lock_cover_count--;
	drawin_update_layer(removed);
	luaL_unref(L, LUA_REGISTRYINDEX, ref);
}

/** awesome.add_lock_cover(wibox) - Register a cover surface for multi-monitor lock.
 * Cover surfaces are promoted to LyrBlock on lock activation to hide desktop
 * content on secondary monitors. */
static int
luaA_awesome_add_lock_cover(lua_State *L)
{
	int arg = 1;
	drawin_t *d = resolve_drawin_arg(L, arg);

	if (!d)
		return luaL_error(L, "expected drawin or wibox, got %s",
		                  luaL_typename(L, arg));

	/* Check if already registered */
	for (int i = 0; i < lua_lock_cover_count; i++) {
		if (lua_lock_covers[i] == d)
			return 0;
	}

	if (lua_lock_cover_count >= MAX_LOCK_COVERS)
		return luaL_error(L, "too many lock covers (max %d)", MAX_LOCK_COVERS);

	lua_pushvalue(L, arg);
	lua_lock_cover_refs[lua_lock_cover_count] = luaL_ref(L, LUA_REGISTRYINDEX);
	lua_lock_covers[lua_lock_cover_count] = d;
	lua_lock_cover_count++;
	drawin_update_layer(d);
	return 0;
}

/** awesome.remove_lock_cover(wibox) - Unregister a cover surface */
static int
luaA_awesome_remove_lock_cover(lua_State *L)
{
	int arg = 1;
	drawin_t *d = resolve_drawin_arg(L, arg);

	if (!d)
		return 0;

	for (int i = 0; i < lua_lock_cover_count; i++) {
		if (lua_lock_covers[i] == d) {
			remove_lock_cover_at(L, i);
			return 0;
		}
	}

	return 0;
}

/** awesome.clear_lock_covers() - Unregister all cover surfaces */
static int
luaA_awesome_clear_lock_covers(lua_State *L)
{
	while (lua_lock_cover_count) remove_lock_cover_at(L, lua_lock_cover_count - 1);
	return 0;
}

static void
lock_hot_reload(lua_State *L, bool lua_safe)
{
	if (lua_locked) {
		fprintf(stderr, "somewm: hot-reload: session was locked, forcing unlock\n");
		lua_locked = 0;
		if (lua_safe)
			some_deactivate_lua_lock();
		else
			some_deactivate_lua_lock_no_focus();
	}

	lua_authenticated = 0;
	lua_lock_surface = NULL;
	luaL_unref(L, LUA_REGISTRYINDEX, lua_lock_surface_ref);
	lua_lock_surface_ref = LUA_NOREF;
	for (int i = 0; i < lua_lock_cover_count; i++) {
		lua_lock_covers[i] = NULL;
		luaL_unref(L, LUA_REGISTRYINDEX, lua_lock_cover_refs[i]);
		lua_lock_cover_refs[i] = LUA_NOREF;
	}
	lua_lock_cover_count = 0;
}

static int64_t
auth_now_usec(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

/** awesome.authenticate(password) - Verify password via PAM
 * Returns true if password matches current user
 * On success, sets authenticated=true (allowing unlock())
 * On failure, authenticated remains false
 * Before the failure delay PAM requested ends, returns false without
 * calling PAM or emitting lock::auth_failed
 */
static int
luaA_awesome_authenticate(lua_State *L)
{
	const char *password = luaL_checkstring(L, 1);
	unsigned delay_usec;

	if (auth_now_usec() < lua_auth_deadline_usec) {
		lua_pushboolean(L, 0);
		return 1;
	}

	/* Authenticate via PAM (from pam_auth.c)
	 * Note: pam_authenticate_user() clears the password from memory */
	int success = pam_authenticate_user(password, &delay_usec,
	                                    lua_auth_message);

	if (success) {
		lua_authenticated = 1;
		lua_auth_message[0] = '\0';
	} else {
		lua_auth_deadline_usec = auth_now_usec() + delay_usec;
		luaA_emit_signal_global_with_stack(L, "lock::auth_failed", 0);
	}

	lua_pushboolean(L, success);
	return 1;
}

/* Private to the bundled lockscreen. Returns the seconds left before
 * authenticate() checks a password (0 when none) and PAM's message from the
 * last failure, or nil when it sent none. */
static int
luaA_awesome_auth_status(lua_State *L)
{
	int64_t left = lua_auth_deadline_usec - auth_now_usec();

	lua_pushnumber(L, left > 0 ? (double)left / 1e6 : 0);
	if (lua_auth_message[0])
		lua_pushstring(L, lua_auth_message);
	else
		lua_pushnil(L);
	return 2;
}

/* ==========================================================================
 * Idle Timeout API
 * ========================================================================== */

/** Timer callback when an idle timeout fires */
static int
idle_timeout_callback(void *data)
{
	IdleTimeout *timeout = data;
	lua_State *L = globalconf_get_lua_State();

	/* Mark as fired so it doesn't fire again until activity resets it */
	timeout->fired = true;

	/* Emit idle::start on first timeout (user became idle). Stays
	 * synchronous: the callback below runs on the next line, and queueing
	 * only the signal would deliver it after the callback it announces. */
	if (!user_is_idle) {
		user_is_idle = true;
		luaA_emit_signal_global_with_stack(L, "idle::start", 0);
	}

	/* Call the Lua callback */
	lua_rawgeti(L, LUA_REGISTRYINDEX, timeout->lua_callback_ref);
	if (lua_pcall(L, 0, 0, 0) != 0) {
		warn("idle timeout '%s' callback error: %s",
		     timeout->name, lua_tostring(L, -1));
		lua_pop(L, 1);
	}

	return 0;  /* Don't repeat (one-shot timer) */
}

/** Find an idle timeout by name, returns index or -1 if not found */
static int
find_idle_timeout(const char *name)
{
	for (int i = 0; i < idle_timeout_count; i++) {
		if (idle_timeouts[i].name && strcmp(idle_timeouts[i].name, name) == 0)
			return i;
	}
	return -1;
}

/** Remove an idle timeout at a given index.
 * \param L The state the callback ref belongs to.
 * \param idx Index into idle_timeouts.
 */
static void
remove_idle_timeout_at(lua_State *L, int idx)
{
	if (idx < 0 || idx >= idle_timeout_count)
		return;

	IdleTimeout *timeout = &idle_timeouts[idx];

	/* Clean up resources */
	if (timeout->timer)
		wl_event_source_remove(timeout->timer);
	if (timeout->lua_callback_ref != LUA_NOREF)
		luaL_unref(L, LUA_REGISTRYINDEX, timeout->lua_callback_ref);
	free(timeout->name);

	/* Shift remaining timeouts down */
	for (int i = idx; i < idle_timeout_count - 1; i++)
		idle_timeouts[i] = idle_timeouts[i + 1];

	idle_timeout_count--;
}

/** Release every idle timeout at hot-reload.
 * The callback refs are unref'd against the state that owns them. The wl
 * timers must go with them: a surviving timer fires idle_timeout_callback,
 * which rawgeti's an old-state ref against the new registry.
 */
static void
idle_timeouts_hot_reload(lua_State *L)
{
	while (idle_timeout_count > 0)
		remove_idle_timeout_at(L, idle_timeout_count - 1);

	user_is_idle = false;
}

static void
reset_idle_timer(IdleTimeout *timeout) {
	timeout->fired = false;
	if (timeout->timer) {
		/* Disable timer if idle timers are inhibited. */
		int ms_delay = idle_timers_inhibited ? 0 : timeout->seconds * 1000;
		wl_event_source_timer_update(timeout->timer, ms_delay);
	}
}

/* Update all idle timers, i.e., update timer with 0 or timeout depending on
 * inhibition. */
static void
reset_all_idle_timers()
{
	for (int i = 0; i < idle_timeout_count; i++) {
		IdleTimeout *timeout = &idle_timeouts[i];
		reset_idle_timer(timeout);
	}
}

/* Set inhibit state for all idle timers and reset timers. */
void
some_idle_timers_set_inhibit(bool inhibit)
{
	if (inhibit == idle_timers_inhibited)
		return;

	idle_timers_inhibited = inhibit;
	reset_all_idle_timers();
}

/* Query Lua-level idle inhibition (for somewm.c idle notifier). */
bool
some_is_lua_idle_inhibited(void)
{
	return lua_idle_inhibited;
}

/** awesome.set_idle_timeout(name, seconds, callback)
 * Add or update a named idle timeout.
 * Multiple timeouts can be active simultaneously.
 * Callbacks fire in order when idle (shortest first).
 */
static int
luaA_awesome_set_idle_timeout(lua_State *L)
{
	const char *name = luaL_checkstring(L, 1);
	int seconds = luaL_checkinteger(L, 2);
	luaL_checktype(L, 3, LUA_TFUNCTION);

	if (seconds <= 0)
		return luaL_error(L, "idle timeout seconds must be positive");

	/* Check if timeout with this name already exists */
	int existing = find_idle_timeout(name);
	if (existing >= 0) {
		/* Remove existing timeout before adding new one */
		remove_idle_timeout_at(L, existing);
	}

	if (idle_timeout_count >= MAX_IDLE_TIMEOUTS)
		return luaL_error(L, "maximum number of idle timeouts (%d) reached", MAX_IDLE_TIMEOUTS);

	/* Store callback in registry */
	lua_pushvalue(L, 3);
	int callback_ref = luaL_ref(L, LUA_REGISTRYINDEX);

	/* Create the timeout entry */
	IdleTimeout *timeout = &idle_timeouts[idle_timeout_count];
	timeout->name = strdup(name);
	timeout->seconds = seconds;
	timeout->lua_callback_ref = callback_ref;

	/* Create and arm the timer */
	timeout->timer = wl_event_loop_add_timer(some_get_event_loop(), idle_timeout_callback, timeout);
	reset_idle_timer(timeout);

	idle_timeout_count++;

	return 0;
}

/** awesome.clear_idle_timeout(name)
 * Remove a named idle timeout.
 */
static int
luaA_awesome_clear_idle_timeout(lua_State *L)
{
	const char *name = luaL_checkstring(L, 1);

	int idx = find_idle_timeout(name);
	if (idx >= 0)
		remove_idle_timeout_at(L, idx);

	return 0;
}

/** awesome.clear_all_idle_timeouts()
 * Remove all idle timeouts.
 */
static int
luaA_awesome_clear_all_idle_timeouts(lua_State *L)
{
	while (idle_timeout_count > 0)
		remove_idle_timeout_at(L, idle_timeout_count - 1);

	return 0;
}

/** Internal DPMS wake function (no signal emission).
 * Wakes all monitors that are currently asleep.
 * Returns true if any monitor was woken.
 */
static bool
dpms_wake_all_monitors(void)
{
	struct wl_list *monitors = some_get_monitors();
	Monitor *m;
	struct wlr_output_state state;
	bool any_woken = false;

	wl_list_for_each(m, monitors, link) {
		if (!m->asleep)
			continue;

		m->gamma_lut_changed = 1;
		m->asleep = 0;

		if (!wlr_output_is_wl(m->wlr_output)) {
			wlr_output_state_init(&state);
			wlr_output_state_set_enabled(&state, true);
			wlr_output_commit_state(m->wlr_output, &state);
			wlr_output_state_finish(&state);
		}
		any_woken = true;
	}
	return any_woken;
}

/** Called from input.c when user activity is detected.
 * Wakes displays unless disabled by configuration, resets uninhibited idle
 * timers, and queues idle::stop if the user was idle.
 */
void
some_notify_activity(void)
{
	if (!globalconf.dpms_ignore_activity && dpms_wake_all_monitors()) {
		some_event_queue_global(SIG_DPMS_ON);
	}

	/* Queue idle::stop signal if user was idle */
	if (user_is_idle) {
		user_is_idle = false;
		some_event_queue_global(SIG_IDLE_STOP);
	}

	/* Reset all idle timers */
	if (!idle_timers_inhibited)
		reset_all_idle_timers();
}

/* ==========================================================================
 * DPMS (Display Power Management) API
 * ========================================================================== */

/** awesome.dpms_off() - Turn off all displays
 * Sets all monitors to DPMS off (sleep) state
 */
static int
luaA_awesome_dpms_off(lua_State *L)
{
	struct wl_list *monitors = some_get_monitors();
	Monitor *m;
	struct wlr_output_state state;
	bool any_changed = false;

	wl_list_for_each(m, monitors, link) {
		if (m->asleep)
			continue;  /* Already off */

		m->gamma_lut_changed = 1;  /* Reapply gamma when re-enabling */
		m->asleep = 1;

		/* Actually disable the output for backends that support it.
		 * Skip Wayland backend: wlr_output_commit_state blocks on
		 * re-enable because it needs a protocol roundtrip. */
		if (!wlr_output_is_wl(m->wlr_output)) {
			wlr_output_state_init(&state);
			wlr_output_state_set_enabled(&state, false);
			wlr_output_commit_state(m->wlr_output, &state);
			wlr_output_state_finish(&state);
		}
		any_changed = true;
	}

	if (any_changed)
		luaA_emit_signal_global_with_stack(L, "dpms::off", 0);
	return 0;
}

/** awesome.dpms_on() - Turn on all displays
 * Wakes all monitors from DPMS off state
 */
static int
luaA_awesome_dpms_on(lua_State *L)
{
	if (dpms_wake_all_monitors())
		luaA_emit_signal_global_with_stack(L, "dpms::on", 0);
	return 0;
}

/** Notify that a drawin is being destroyed.
 * Clears any lock surface/cover pointers that reference this drawin.
 * Called from drawin_wipe() to prevent dangling pointers.
 */
void
some_notify_drawin_destroyed(drawin_t *w)
{
	if (!w)
		return;

	lua_State *L = globalconf_get_lua_State();

	/* Check if this was the lock surface */
	if (w == lua_lock_surface) {
		if (lua_lock_surface_ref != LUA_NOREF) {
			luaL_unref(L, LUA_REGISTRYINDEX, lua_lock_surface_ref);
			lua_lock_surface_ref = LUA_NOREF;
		}
		lua_lock_surface = NULL;

		/* If locked with no lock surface, force-unlock to avoid
		 * bricking the session (no UI, no VT switch, no recovery) */
		if (lua_locked) {
			fprintf(stderr, "somewm: CRITICAL: lock surface destroyed while locked, forcing unlock\n");
			lua_locked = 0;
			lua_authenticated = 0;
			some_deactivate_lua_lock();
			luaA_emit_signal_global("lock::deactivate");
		}
	}

	/* Check if this was a lock cover */
	for (int i = 0; i < lua_lock_cover_count; i++) {
		if (lua_lock_covers[i] == w) {
			remove_lock_cover_at(L, i);
			break;
		}
	}
}

/* Getter functions for somewm.c to query lock state */
int some_is_lua_locked(void) { return lua_locked; }
drawin_t *some_get_lua_lock_surface(void) { return lua_lock_surface; }
drawin_t **some_get_lua_lock_covers(int *count) {
	*count = lua_lock_cover_count;
	return lua_lock_covers;
}

bool some_is_lock_drawin(drawin_t *d) {
	if (!d) return false;
	if (d == lua_lock_surface) return true;
	for (int i = 0; i < lua_lock_cover_count; i++) {
		if (lua_lock_covers[i] == d)
			return true;
	}
	return false;
}

/* awesome module methods */
#ifdef SOMEWM_BENCH
#include "bench.h"

static void
bench_push_stage_table(lua_State *L, bench_stage_t stage)
{
    uint64_t min_ns, max_ns, avg_ns, p99_ns;
    bench_stage_stats_get(stage, &min_ns, &max_ns, &avg_ns, &p99_ns);

    lua_newtable(L);
    lua_pushnumber(L, (double)min_ns / 1000.0);
    lua_setfield(L, -2, "min_us");
    lua_pushnumber(L, (double)max_ns / 1000.0);
    lua_setfield(L, -2, "max_us");
    lua_pushnumber(L, (double)avg_ns / 1000.0);
    lua_setfield(L, -2, "avg_us");
    lua_pushnumber(L, (double)p99_ns / 1000.0);
    lua_setfield(L, -2, "p99_us");
}

static int
luaA_awesome_bench_stats(lua_State *L)
{
    lua_newtable(L);

    /* Signal counters (backward-compatible top-level fields) */
    lua_pushinteger(L, (lua_Integer)bench_signal_emit_count);
    lua_setfield(L, -2, "signal_emit_count");
    lua_pushinteger(L, (lua_Integer)bench_signal_handler_calls);
    lua_setfield(L, -2, "signal_handler_calls");
    lua_pushinteger(L, (lua_Integer)bench_signal_lookup_misses);
    lua_setfield(L, -2, "signal_lookup_misses");

    /* Frame timing (backward-compatible top-level fields) */
    uint64_t count, min_ns, max_ns, avg_ns, p99_ns;
    bench_frame_stats_get(&count, &min_ns, &max_ns, &avg_ns, &p99_ns);
    lua_pushinteger(L, (lua_Integer)count);
    lua_setfield(L, -2, "refresh_count");
    lua_pushnumber(L, (double)min_ns / 1000.0);
    lua_setfield(L, -2, "refresh_min_us");
    lua_pushnumber(L, (double)max_ns / 1000.0);
    lua_setfield(L, -2, "refresh_max_us");
    lua_pushnumber(L, (double)avg_ns / 1000.0);
    lua_setfield(L, -2, "refresh_avg_us");
    lua_pushnumber(L, (double)p99_ns / 1000.0);
    lua_setfield(L, -2, "refresh_p99_us");

    /* Lua memory (backward-compatible) */
    lua_pushnumber(L, lua_gc(L, LUA_GCCOUNT, 0) + lua_gc(L, LUA_GCCOUNTB, 0) / 1024.0);
    lua_setfield(L, -2, "lua_memory_kb");

    /* Per-stage frame budget timing */
    lua_newtable(L);
    for (int i = 0; i < BENCH_STAGE_COUNT; i++) {
        bench_push_stage_table(L, i);
        lua_setfield(L, -2, bench_stage_names[i]);
    }
    lua_setfield(L, -2, "stages");

    /* C/Lua boundary crossings per frame */
    double cross_avg;
    uint64_t cross_max;
    bench_crossings_stats_get(&cross_avg, &cross_max);
    lua_newtable(L);
    lua_pushnumber(L, cross_avg);
    lua_setfield(L, -2, "avg");
    lua_pushinteger(L, (lua_Integer)cross_max);
    lua_setfield(L, -2, "max");
    lua_setfield(L, -2, "crossings_per_frame");

    /* Input-to-display latency */
    {
        uint64_t il_count, il_avg, il_p99, il_max;
        bench_input_latency_stats_get(&il_count, &il_avg, &il_p99, &il_max);
        lua_newtable(L);
        lua_pushinteger(L, (lua_Integer)il_count);
        lua_setfield(L, -2, "count");
        lua_pushnumber(L, (double)il_avg / 1000.0);
        lua_setfield(L, -2, "avg_us");
        lua_pushnumber(L, (double)il_p99 / 1000.0);
        lua_setfield(L, -2, "p99_us");
        lua_pushnumber(L, (double)il_max / 1000.0);
        lua_setfield(L, -2, "max_us");
        lua_setfield(L, -2, "input_latency");
    }

    /* Client manage latency */
    {
        uint64_t ml_count, ml_avg, ml_p99, ml_max;
        bench_manage_latency_stats_get(&ml_count, &ml_avg, &ml_p99, &ml_max);
        lua_newtable(L);
        lua_pushinteger(L, (lua_Integer)ml_count);
        lua_setfield(L, -2, "count");
        lua_pushnumber(L, (double)ml_avg / 1000.0);
        lua_setfield(L, -2, "avg_us");
        lua_pushnumber(L, (double)ml_p99 / 1000.0);
        lua_setfield(L, -2, "p99_us");
        lua_pushnumber(L, (double)ml_max / 1000.0);
        lua_setfield(L, -2, "max_us");
        lua_setfield(L, -2, "manage_latency");
    }

    /* Render (compositing) phase timing */
    {
        uint64_t r_count, r_min, r_max, r_avg, r_p99;
        bench_render_stats_get(&r_count, &r_min, &r_max, &r_avg, &r_p99);
        lua_newtable(L);
        lua_pushinteger(L, (lua_Integer)r_count);
        lua_setfield(L, -2, "count");
        lua_pushnumber(L, (double)r_min / 1000.0);
        lua_setfield(L, -2, "min_us");
        lua_pushnumber(L, (double)r_max / 1000.0);
        lua_setfield(L, -2, "max_us");
        lua_pushnumber(L, (double)r_avg / 1000.0);
        lua_setfield(L, -2, "avg_us");
        lua_pushnumber(L, (double)r_p99 / 1000.0);
        lua_setfield(L, -2, "p99_us");
        lua_setfield(L, -2, "render");
    }

    /* Memory counters */
    lua_newtable(L);
    lua_pushnumber(L, lua_gc(L, LUA_GCCOUNT, 0) + lua_gc(L, LUA_GCCOUNTB, 0) / 1024.0);
    lua_setfield(L, -2, "lua_kb");
    lua_pushinteger(L, (lua_Integer)globalconf.clients.len);
    lua_setfield(L, -2, "clients");
    lua_pushinteger(L, (lua_Integer)globalconf.drawins.len);
    lua_setfield(L, -2, "drawins");

    lua_setfield(L, -2, "memory");

    return 1;
}

static int
luaA_awesome_bench_reset(lua_State *L)
{
    (void)L;
    bench_reset_all();
    return 0;
}
#endif

const luaL_Reg awesome_methods[] = {
	{ "quit", luaA_awesome_quit },
	{ "spawn", luaA_spawn },
	{ "new_client_placement", luaA_awesome_new_client_placement },
	{ "get_cursor_position", luaA_awesome_get_cursor_position },
	{ "get_cursor_monitor", luaA_awesome_get_cursor_monitor },
	{ "connect_signal", luaA_awesome_connect_signal },
	{ "disconnect_signal", luaA_awesome_disconnect_signal },
	{ "emit_signal", luaA_awesome_emit_signal },
	{ "_get_key_name", luaA_awesome_get_key_name },
	{ "xkb_get_group_names", luaA_awesome_xkb_get_group_names },
	{ "xkb_get_layout_group", luaA_awesome_xkb_get_layout_group },
	{ "xkb_set_layout_group", luaA_awesome_xkb_set_layout_group },
	{ "xrdb_get_value", luaA_awesome_xrdb_get_value },
	{ "register_xproperty", luaA_awesome_register_xproperty },
	{ "pixbuf_to_surface", luaA_pixbuf_to_surface },
	{ "sync", luaA_awesome_sync },
	{ "_set_input_setting", luaA_awesome_set_input_setting },
	{ "_set_input_rules", luaA_awesome_set_input_rules },
	{ "_set_keyboard_setting", luaA_awesome_set_keyboard_setting },
	{ "set_preferred_icon_size", luaA_awesome_set_preferred_icon_size },
	{ "exec", luaA_exec },
	{ "kill", luaA_kill },
	{ "load_image", luaA_load_image },
	{ "restart", luaA_restart },
	{ "shadow_reload", luaA_awesome_shadow_reload },
#ifdef TEST_PAM
    { "_test_clay_capacity", luaA_awesome_test_clay_capacity },
    { "_test_clay_failure", luaA_awesome_test_clay_failure },
#endif
	{ "_test_add_output", luaA_awesome_test_add_output },
	{ "_test_redeclare", luaA_awesome_test_redeclare },
	{ "_clay_dirty", luaA_awesome_clay_dirty },
	{ "_animation_theme_changed", luaA_awesome_animation_theme_changed },
	{ "_clay_tree", luaA_awesome_clay_tree },
	{ "_memory_stats", luaA_awesome_memory_stats },
	{ "_clay_scroll_get", luaA_awesome_clay_scroll_get },
	{ "_clay_scroll_set", luaA_awesome_clay_scroll_set },
	{ "_clay_font", luaA_awesome_clay_font },
	{ "_clay_measure", luaA_awesome_clay_measure },
	{ "_surface_pixels", luaA_awesome_surface_pixels },
	{ "_path_ops", luaA_awesome_path_ops },
	{ "_inspector_style", luaA_awesome_inspector_style },
	{ "_test_declare_order", luaA_awesome_test_declare_order },
	{ "_test_widget_boxes", luaA_awesome_test_widget_boxes },
	{ "_test_node_id", luaA_awesome_test_node_id },
	{ "_test_node_solved", luaA_awesome_test_node_solved },
	/* Lock API methods */
	{ "lock", luaA_awesome_lock },
	{ "unlock", luaA_awesome_unlock },
	{ "set_lock_surface", luaA_awesome_set_lock_surface },
	{ "clear_lock_surface", luaA_awesome_clear_lock_surface },
	{ "add_lock_cover", luaA_awesome_add_lock_cover },
	{ "remove_lock_cover", luaA_awesome_remove_lock_cover },
	{ "clear_lock_covers", luaA_awesome_clear_lock_covers },
	{ "authenticate", luaA_awesome_authenticate },
	{ "_auth_status", luaA_awesome_auth_status },
	/* Idle timeout API methods */
	{ "set_idle_timeout", luaA_awesome_set_idle_timeout },
	{ "clear_idle_timeout", luaA_awesome_clear_idle_timeout },
	{ "clear_all_idle_timeouts", luaA_awesome_clear_all_idle_timeouts },
	/* DPMS (display power management) API methods */
	{ "dpms_off", luaA_awesome_dpms_off },
	{ "dpms_on", luaA_awesome_dpms_on },
#ifdef SOMEWM_BENCH
	{ "bench_stats", luaA_awesome_bench_stats },
	{ "bench_reset", luaA_awesome_bench_reset },
#endif
	{ NULL, NULL }
};

/** Get currently active modifiers, served as awesome._active_modifiers.
 * Reads the keyboard group's xkb state, so it covers real keys and
 * root.fake_input keys.
 * \return Table of active modifier names (e.g. {"Control", "Mod1"})
 */
static int
luaA_get_active_modifiers(lua_State *L)
{
	struct xkb_state *state = some_xkb_get_state();
	int n = 0;

	lua_newtable(L);
	if (!state)
		return 1;

	/* xkbcommon always puts the 8 real modifiers at indices 0-7, named
	 * Shift, Lock, Control, Mod1..Mod5, the same keys as awesome._modifiers. */
	struct xkb_keymap *keymap = xkb_state_get_keymap(state);
	for (xkb_mod_index_t i = 0; i < 8; i++) {
		if (xkb_state_mod_index_is_active(state, i, XKB_STATE_MODS_EFFECTIVE) > 0) {
			lua_pushstring(L, xkb_keymap_mod_get_name(keymap, i));
			lua_rawseti(L, -2, ++n);
		}
	}
	return 1;
}

/** awesome.__index handler for property access */
static int
luaA_awesome_index(lua_State *L)
{
	const char *key = luaL_checkstring(L, 2);

	if (A_STREQ(key, "version")) {
		lua_pushstring(L, VERSION);
		return 1;
	}

	if (A_STREQ(key, "release")) {
		lua_pushliteral(L, "somewm");
		return 1;
	}

	if (A_STREQ(key, "_active_modifiers"))
		return luaA_get_active_modifiers(L);

	if (A_STREQ(key, "startup_errors")) {
		if (globalconf.load.startup_errors.len == 0)
			return 0;
		lua_pushstring(L, globalconf.load.startup_errors.s);
		return 1;
	}

	if (A_STREQ(key, "x11_fallback_info")) {
		if (!globalconf.load.x11_fallback.config_path)
			return 0;

		lua_newtable(L);

		lua_pushstring(L, globalconf.load.x11_fallback.config_path);
		lua_setfield(L, -2, "config_path");

		lua_pushinteger(L, globalconf.load.x11_fallback.line_number);
		lua_setfield(L, -2, "line_number");

		lua_pushstring(L, globalconf.load.x11_fallback.pattern_desc);
		lua_setfield(L, -2, "pattern");

		lua_pushstring(L, globalconf.load.x11_fallback.suggestion);
		lua_setfield(L, -2, "suggestion");

		if (globalconf.load.x11_fallback.line_content) {
			lua_pushstring(L, globalconf.load.x11_fallback.line_content);
			lua_setfield(L, -2, "line_content");
		}

		return 1;
	}

	if (A_STREQ(key, "log_level")) {
		const char *level_str = "error";
		switch (globalconf.log_level) {
			case 0: level_str = "silent"; break;
			case 1: level_str = "error"; break;
			case 2: level_str = "info"; break;
			case 3: level_str = "debug"; break;
		}
		lua_pushstring(L, level_str);
		return 1;
	}

	/* Monotonic count of presented output frames. Test hook for observing that a
	 * redraw actually reached the screen (see tests/test-widget-idle-repaint.lua). */
	if (A_STREQ(key, "_test_frame_count")) {
		lua_pushinteger(L, (lua_Integer)globalconf.frame_commit_count);
		return 1;
	}

	if (A_STREQ(key, "bypass_surface_visibility")) {
		lua_pushboolean(L, globalconf.appearance.bypass_surface_visibility);
		return 1;
	}

	if (A_STREQ(key, "startup")) {
		/* Upstream restarts by execvp, so its rc.lua and client scan
		 * always run before the loop exists. Ours run inside the loop
		 * during a hot-reload, which must read as startup too. */
		lua_pushboolean(L, globalconf.loop == NULL ||
			globalconf.hot_reload_in_progress);
		return 1;
	}

	/* Compositor readiness milestones (counterparts of "somewm::ready" and
	 * "xwayland::ready" signals). True once the corresponding signal has
	 * fired at least once; persists across hot-reload via globalconf. */
	if (A_STREQ(key, "somewm_ready")) {
		lua_pushboolean(L, globalconf.somewm_ready_seen);
		return 1;
	}

	if (A_STREQ(key, "xwayland_ready")) {
		lua_pushboolean(L, globalconf.xwayland_ready_seen);
		return 1;
	}

	/* Lock API properties */
	if (A_STREQ(key, "locked")) {
		lua_pushboolean(L, lua_locked);
		return 1;
	}

	if (A_STREQ(key, "lock_surface")) {
		if (lua_lock_surface) {
			luaA_object_push(L, lua_lock_surface);
		} else {
			lua_pushnil(L);
		}
		return 1;
	}

	if (A_STREQ(key, "lock_mechanism")) {
		if (lua_locked)
			lua_pushliteral(L, "lua");
		else if (some_is_ext_session_locked())
			lua_pushliteral(L, "ext");
		else
			lua_pushnil(L);
		return 1;
	}

	/* Idle API properties */
	if (A_STREQ(key, "idle")) {
		lua_pushboolean(L, user_is_idle);
		return 1;
	}

	if (A_STREQ(key, "idle_inhibit")) {
		lua_pushboolean(L, lua_idle_inhibited);
		return 1;
	}

	if (A_STREQ(key, "idle_inhibited")) {
		lua_pushboolean(L, some_is_idle_inhibited() || lua_idle_inhibited);
		return 1;
	}

	if (A_STREQ(key, "inhibitors")) {
		return some_push_idle_inhibitors(L);
	}

	if (A_STREQ(key, "inhibitor_count")) {
		lua_pushinteger(L, some_idle_inhibitor_count());
		return 1;
	}

	if (A_STREQ(key, "idle_timeouts")) {
		/* Return table of {name = {seconds = N, fired = bool}, ...} */
		lua_createtable(L, 0, idle_timeout_count);
		for (int i = 0; i < idle_timeout_count; i++) {
			lua_createtable(L, 0, 2);
			lua_pushinteger(L, idle_timeouts[i].seconds);
			lua_setfield(L, -2, "seconds");
			lua_pushboolean(L, idle_timeouts[i].fired);
			lua_setfield(L, -2, "fired");
			lua_setfield(L, -2, idle_timeouts[i].name);
		}
		return 1;
	}

	if (A_STREQ(key, "dpms_ignore_activity")) {
		lua_pushboolean(L, globalconf.dpms_ignore_activity);
		return 1;
	}

	/* DPMS state property */
	if (A_STREQ(key, "dpms_state")) {
		/* Return table of {output_name = "on"/"off", ...} */
		struct wl_list *monitors = some_get_monitors();
		Monitor *m;
		lua_newtable(L);
		wl_list_for_each(m, monitors, link) {
			lua_pushstring(L, m->asleep ? "off" : "on");
			lua_setfield(L, -2, m->wlr_output->name);
		}
		return 1;
	}

	lua_rawget(L, 1);
	return 1;
}

/** awesome.__newindex handler for property setting */
static int
luaA_awesome_newindex(lua_State *L)
{
	const char *key = luaL_checkstring(L, 2);

	if (A_STREQ(key, "log_level")) {
		const char *val = luaL_checkstring(L, 3);
		int new_level = 1;

		if (strcmp(val, "silent") == 0)      new_level = 0;
		else if (strcmp(val, "error") == 0)  new_level = 1;
		else if (strcmp(val, "info") == 0)   new_level = 2;
		else if (strcmp(val, "debug") == 0)  new_level = 3;

		globalconf.log_level = new_level;
		wlr_log_init(new_level, NULL);

		return 0;
	}

	if (A_STREQ(key, "bypass_surface_visibility")) {
		globalconf.appearance.bypass_surface_visibility = lua_toboolean(L, 3);
		return 0;
	}

	if (A_STREQ(key, "idle_inhibit")) {
		lua_idle_inhibited = lua_toboolean(L, 3);
		some_recompute_idle_inhibit();
		return 0;
	}

	if (A_STREQ(key, "dpms_ignore_activity")) {
		globalconf.dpms_ignore_activity = lua_toboolean(L, 3);
		return 0;
	}

	lua_rawset(L, 1);
	return 0;
}

/** Setup the awesome Lua module */
void
luaA_awesome_setup(lua_State *L)
{
	luaA_openlib(L, "awesome", awesome_methods, NULL);

	lua_getglobal(L, "awesome");
	lua_newtable(L);
	lua_pushcfunction(L, luaA_awesome_index);
	lua_setfield(L, -2, "__index");
	lua_pushcfunction(L, luaA_awesome_newindex);
	lua_setfield(L, -2, "__newindex");
	lua_setmetatable(L, -2);
	lua_pop(L, 1);

	lua_getglobal(L, "awesome");

	lua_newtable(L);

	lua_newtable(L);
	lua_newtable(L);
	lua_pushnumber(L, 0xffe1);
	lua_setfield(L, -2, "keysym");
	lua_rawseti(L, -2, 1);
	lua_setfield(L, -2, "Shift");

	lua_newtable(L);
	lua_newtable(L);
	lua_pushnumber(L, 0xffe3);
	lua_setfield(L, -2, "keysym");
	lua_rawseti(L, -2, 1);
	lua_setfield(L, -2, "Control");

	lua_newtable(L);
	lua_newtable(L);
	lua_pushnumber(L, 0xffe9);
	lua_setfield(L, -2, "keysym");
	lua_rawseti(L, -2, 1);
	lua_setfield(L, -2, "Mod1");

	lua_newtable(L);
	lua_newtable(L);
	lua_pushnumber(L, 0xffeb);
	lua_setfield(L, -2, "keysym");
	lua_rawseti(L, -2, 1);
	lua_setfield(L, -2, "Mod4");

	lua_newtable(L);
	lua_newtable(L);
	lua_pushnumber(L, 0xfe03);
	lua_setfield(L, -2, "keysym");
	lua_rawseti(L, -2, 1);
	lua_setfield(L, -2, "Mod5");

	lua_setfield(L, -2, "_modifiers");

	lua_pushboolean(L, 1);
	lua_setfield(L, -2, "composite_manager_running");

	lua_pushstring(L, DATADIR "/somewm/themes");
	lua_setfield(L, -2, "themes_path");

	lua_pushliteral(L, "");
	lua_setfield(L, -2, "conffile");

	lua_pop(L, 1);
}

/** Set the conffile path in awesome.conffile */
void
luaA_awesome_set_conffile(lua_State *L, const char *conffile)
{
	lua_getglobal(L, "awesome");
	lua_pushstring(L, conffile);
	lua_setfield(L, -2, "conffile");
	lua_pop(L, 1);
}

/* End of awesome module code */

/** Initialize EWMH atoms (Extended Window Manager Hints).
 * This function interns all 46 EWMH atoms from the X server.
 * Uses the batched cookie pattern from AwesomeWM for efficiency:
 * send all requests first, then collect all replies.
 * \param conn XCB connection to X server (from XWayland)
 */
void
init_ewmh_atoms(xcb_connection_t *conn)
{
	xcb_intern_atom_cookie_t cookies[47];  /* 46 EWMH + 1 UTF8_STRING */
	xcb_intern_atom_reply_t *reply;
	int i;

	if (!conn) return;

	/* Batch all xcb_intern_atom requests first (AwesomeWM pattern) */
	i = 0;

	/* Root Window Atoms (WM capabilities) */
	cookies[i++] = xcb_intern_atom(conn, 0, 13, "_NET_SUPPORTED");
	cookies[i++] = xcb_intern_atom(conn, 0, 25, "_NET_SUPPORTING_WM_CHECK");
	cookies[i++] = xcb_intern_atom(conn, 0, 16, "_NET_CLIENT_LIST");
	cookies[i++] = xcb_intern_atom(conn, 0, 25, "_NET_CLIENT_LIST_STACKING");
	cookies[i++] = xcb_intern_atom(conn, 0, 23, "_NET_NUMBER_OF_DESKTOPS");
	cookies[i++] = xcb_intern_atom(conn, 0, 19, "_NET_DESKTOP_NAMES");
	cookies[i++] = xcb_intern_atom(conn, 0, 21, "_NET_CURRENT_DESKTOP");
	cookies[i++] = xcb_intern_atom(conn, 0, 19, "_NET_ACTIVE_WINDOW");
	cookies[i++] = xcb_intern_atom(conn, 0, 18, "_NET_CLOSE_WINDOW");
	cookies[i++] = xcb_intern_atom(conn, 0, 12, "_NET_WM_NAME");
	cookies[i++] = xcb_intern_atom(conn, 0, 20, "_NET_WM_VISIBLE_NAME");
	cookies[i++] = xcb_intern_atom(conn, 0, 17, "_NET_WM_ICON_NAME");
	cookies[i++] = xcb_intern_atom(conn, 0, 25, "_NET_WM_VISIBLE_ICON_NAME");
	cookies[i++] = xcb_intern_atom(conn, 0, 22, "_NET_DESKTOP_GEOMETRY");
	cookies[i++] = xcb_intern_atom(conn, 0, 22, "_NET_DESKTOP_VIEWPORT");
	cookies[i++] = xcb_intern_atom(conn, 0, 13, "_NET_WORKAREA");

	/* Client Window Atoms (client properties) */
	cookies[i++] = xcb_intern_atom(conn, 0, 15, "_NET_WM_DESKTOP");
	cookies[i++] = xcb_intern_atom(conn, 0, 13, "_NET_WM_STATE");
	cookies[i++] = xcb_intern_atom(conn, 0, 20, "_NET_WM_STATE_STICKY");
	cookies[i++] = xcb_intern_atom(conn, 0, 25, "_NET_WM_STATE_SKIP_TASKBAR");
	cookies[i++] = xcb_intern_atom(conn, 0, 25, "_NET_WM_STATE_FULLSCREEN");
	cookies[i++] = xcb_intern_atom(conn, 0, 29, "_NET_WM_STATE_MAXIMIZED_HORZ");
	cookies[i++] = xcb_intern_atom(conn, 0, 29, "_NET_WM_STATE_MAXIMIZED_VERT");
	cookies[i++] = xcb_intern_atom(conn, 0, 19, "_NET_WM_STATE_ABOVE");
	cookies[i++] = xcb_intern_atom(conn, 0, 19, "_NET_WM_STATE_BELOW");
	cookies[i++] = xcb_intern_atom(conn, 0, 19, "_NET_WM_STATE_MODAL");
	cookies[i++] = xcb_intern_atom(conn, 0, 20, "_NET_WM_STATE_HIDDEN");
	cookies[i++] = xcb_intern_atom(conn, 0, 31, "_NET_WM_STATE_DEMANDS_ATTENTION");

	/* Window Type Atoms */
	cookies[i++] = xcb_intern_atom(conn, 0, 19, "_NET_WM_WINDOW_TYPE");
	cookies[i++] = xcb_intern_atom(conn, 0, 27, "_NET_WM_WINDOW_TYPE_DESKTOP");
	cookies[i++] = xcb_intern_atom(conn, 0, 24, "_NET_WM_WINDOW_TYPE_DOCK");
	cookies[i++] = xcb_intern_atom(conn, 0, 27, "_NET_WM_WINDOW_TYPE_TOOLBAR");
	cookies[i++] = xcb_intern_atom(conn, 0, 24, "_NET_WM_WINDOW_TYPE_MENU");
	cookies[i++] = xcb_intern_atom(conn, 0, 27, "_NET_WM_WINDOW_TYPE_UTILITY");
	cookies[i++] = xcb_intern_atom(conn, 0, 26, "_NET_WM_WINDOW_TYPE_SPLASH");
	cookies[i++] = xcb_intern_atom(conn, 0, 26, "_NET_WM_WINDOW_TYPE_DIALOG");
	cookies[i++] = xcb_intern_atom(conn, 0, 33, "_NET_WM_WINDOW_TYPE_DROPDOWN_MENU");
	cookies[i++] = xcb_intern_atom(conn, 0, 30, "_NET_WM_WINDOW_TYPE_POPUP_MENU");
	cookies[i++] = xcb_intern_atom(conn, 0, 27, "_NET_WM_WINDOW_TYPE_TOOLTIP");
	cookies[i++] = xcb_intern_atom(conn, 0, 32, "_NET_WM_WINDOW_TYPE_NOTIFICATION");
	cookies[i++] = xcb_intern_atom(conn, 0, 25, "_NET_WM_WINDOW_TYPE_COMBO");
	cookies[i++] = xcb_intern_atom(conn, 0, 23, "_NET_WM_WINDOW_TYPE_DND");
	cookies[i++] = xcb_intern_atom(conn, 0, 26, "_NET_WM_WINDOW_TYPE_NORMAL");

	/* Icon & PID Atoms */
	cookies[i++] = xcb_intern_atom(conn, 0, 12, "_NET_WM_ICON");
	cookies[i++] = xcb_intern_atom(conn, 0, 11, "_NET_WM_PID");

	/* Strut Atom */
	cookies[i++] = xcb_intern_atom(conn, 0, 21, "_NET_WM_STRUT_PARTIAL");

	/* UTF8_STRING for text properties */
	cookies[i++] = xcb_intern_atom(conn, 0, 11, "UTF8_STRING");

	/* Now collect all replies (same order as requests) */
	i = 0;

	/* Root Window Atoms */
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_SUPPORTED = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_SUPPORTING_WM_CHECK = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_CLIENT_LIST = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_CLIENT_LIST_STACKING = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_NUMBER_OF_DESKTOPS = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_DESKTOP_NAMES = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_CURRENT_DESKTOP = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_ACTIVE_WINDOW = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_CLOSE_WINDOW = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_NAME = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_VISIBLE_NAME = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_ICON_NAME = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_VISIBLE_ICON_NAME = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_DESKTOP_GEOMETRY = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_DESKTOP_VIEWPORT = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WORKAREA = reply->atom; free(reply); }

	/* Client Window Atoms */
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_DESKTOP = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_STATE = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_STATE_STICKY = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_STATE_SKIP_TASKBAR = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_STATE_FULLSCREEN = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_STATE_MAXIMIZED_HORZ = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_STATE_MAXIMIZED_VERT = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_STATE_ABOVE = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_STATE_BELOW = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_STATE_MODAL = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_STATE_HIDDEN = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_STATE_DEMANDS_ATTENTION = reply->atom; free(reply); }

	/* Window Type Atoms */
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_WINDOW_TYPE = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_WINDOW_TYPE_DESKTOP = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_WINDOW_TYPE_DOCK = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_WINDOW_TYPE_TOOLBAR = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_WINDOW_TYPE_MENU = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_WINDOW_TYPE_UTILITY = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_WINDOW_TYPE_SPLASH = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_WINDOW_TYPE_DIALOG = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_WINDOW_TYPE_DROPDOWN_MENU = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_WINDOW_TYPE_POPUP_MENU = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_WINDOW_TYPE_TOOLTIP = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_WINDOW_TYPE_NOTIFICATION = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_WINDOW_TYPE_COMBO = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_WINDOW_TYPE_DND = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_WINDOW_TYPE_NORMAL = reply->atom; free(reply); }

	/* Icon & PID Atoms */
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_ICON = reply->atom; free(reply); }
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_PID = reply->atom; free(reply); }

	/* Strut Atom */
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { _NET_WM_STRUT_PARTIAL = reply->atom; free(reply); }

	/* UTF8_STRING */
	reply = xcb_intern_atom_reply(conn, cookies[i++], NULL);
	if (reply) { UTF8_STRING = reply->atom; free(reply); }

}

/** UTF-8 aware string length computing.
 * \param L The Lua VM state.
 * \return The number of elements pushed on stack.
 */
static int
luaA_mbstrlen(lua_State *L)
{
    const char *cmd = luaL_checkstring(L, 1);
    lua_pushinteger(L, (ssize_t) mbstowcs(NULL, cmd ? cmd : "", 0));
    return 1;
}

/** Enhanced type() function which recognizes awesome objects (AwesomeWM pattern).
 * This is critical for the Lua code to differentiate between generic userdata
 * and our custom C objects like button, key, client, etc.
 * \param L The Lua VM state.
 * \return The number of arguments pushed on the stack (1 = typename string).
 */
static int
luaAe_type(lua_State *L)
{
	luaL_checkany(L, 1);
	lua_pushstring(L, luaA_typename(L, 1));
	return 1;
}

/** Add AwesomeWM-compatible Lua extensions.
 * \param L The Lua VM state.
 */
static void
luaA_fixups(lua_State *L)
{
	/* Export string.wlen for UTF-8 aware string length */
	lua_getglobal(L, "string");
	lua_pushcfunction(L, luaA_mbstrlen);
	lua_setfield(L, -2, "wlen");
	lua_pop(L, 1);

	/* Replace type() with enhanced version that recognizes awesome objects.
	 * This is CRITICAL for awful.button/awful.key legacy compatibility.
	 * Without this, type(button_obj) returns "userdata" instead of "button",
	 * breaking the join_if checks in gears.object.properties. */
	lua_pushcfunction(L, luaAe_type);
	lua_setglobal(L, "type");

	/* Install Lua 5.3/5.4 compatibility stubs for helpful error messages.
	 * LuaJIT and Lua 5.1/5.2 don't have these features, so user configs
	 * that try to use them get confusing errors. These stubs provide
	 * clear messages about what's wrong and how to fix it. */
#if LUA_VERSION_NUM < 503
	/* utf8 library stub (Lua 5.3+) */
	if (luaL_dostring(L,
		"utf8 = setmetatable({}, {\n"
		"    __index = function(t, k)\n"
		"        error('utf8.' .. k .. '() requires Lua 5.3+.\\n'\n"
		"              .. 'somewm uses ' .. _VERSION .. ' (LuaJIT).\\n'\n"
		"              .. 'Use GLib UTF-8 functions via LGI instead:\\n'\n"
		"              .. '  local lgi = require(\"lgi\")\\n'\n"
		"              .. '  local GLib = lgi.GLib\\n'\n"
		"              .. '  GLib.utf8_strlen(str, -1)  -- instead of utf8.len()', 2)\n"
		"    end\n"
		"})") != 0) {
		fprintf(stderr, "somewm: warning: failed to create utf8 stub: %s\n",
			lua_tostring(L, -1));
		lua_pop(L, 1);
	}

	/* string.pack/unpack stubs (Lua 5.3+) */
	if (luaL_dostring(L,
		"if not string.pack then\n"
		"    string.pack = function()\n"
		"        error('string.pack() requires Lua 5.3+. somewm uses ' .. _VERSION, 2)\n"
		"    end\n"
		"    string.unpack = function()\n"
		"        error('string.unpack() requires Lua 5.3+. somewm uses ' .. _VERSION, 2)\n"
		"    end\n"
		"    string.packsize = function()\n"
		"        error('string.packsize() requires Lua 5.3+. somewm uses ' .. _VERSION, 2)\n"
		"    end\n"
		"end") != 0) {
		fprintf(stderr, "somewm: warning: failed to create string.pack stubs: %s\n",
			lua_tostring(L, -1));
		lua_pop(L, 1);
	}

	/* table.move stub (Lua 5.3+) */
	if (luaL_dostring(L,
		"if not table.move then\n"
		"    table.move = function()\n"
		"        error('table.move() requires Lua 5.3+. somewm uses ' .. _VERSION .. '.\\n'\n"
		"              .. 'Use a manual loop instead:\\n'\n"
		"              .. '  for i = f, e do dest[t+i-f] = src[i] end', 2)\n"
		"    end\n"
		"end") != 0) {
		fprintf(stderr, "somewm: warning: failed to create table.move stub: %s\n",
			lua_tostring(L, -1));
		lua_pop(L, 1);
	}

	/* warn() stub (Lua 5.4) */
	if (luaL_dostring(L,
		"if not warn then\n"
		"    warn = function(msg)\n"
		"        -- warn() is Lua 5.4 only, just print to stderr as fallback\n"
		"        io.stderr:write('Lua warning: ' .. tostring(msg) .. '\\n')\n"
		"    end\n"
		"end") != 0) {
		fprintf(stderr, "somewm: warning: failed to create warn stub: %s\n",
			lua_tostring(L, -1));
		lua_pop(L, 1);
	}
#endif /* LUA_VERSION_NUM < 503 */

	/* Wrap io.popen with automatic timeout to prevent hanging on blocking commands.
	 * This is critical for graceful fallback - any io.popen that hangs for more
	 * than 3 seconds will be killed, allowing the config to fail and fallback. */
	if (luaL_dostring(L,
		"do\n"
		"    local original_popen = io.popen\n"
		"    io.popen = function(cmd, mode)\n"
		"        -- Wrap command with timeout (3 seconds) to prevent hangs\n"
		"        -- The timeout command kills the subprocess if it takes too long\n"
		"        local wrapped_cmd = 'timeout -s 9 3 sh -c ' .. string.format('%q', cmd)\n"
		"        return original_popen(wrapped_cmd, mode)\n"
		"    end\n"
		"    -- Store original for code that really needs unbounded popen\n"
		"    io.popen_raw = original_popen\n"
		"end") != 0) {
		fprintf(stderr, "somewm: warning: failed to wrap io.popen: %s\n",
			lua_tostring(L, -1));
		lua_pop(L, 1);
	}

	/* CRITICAL: Prevent GTK from calling gtk_init_check() during lgi.require().
	 *
	 * When running inside a Wayland compositor, GTK's init tries to connect
	 * as a Wayland client to WAYLAND_DISPLAY. But the compositor's event loop
	 * is blocked waiting for Lua to finish loading, causing a deadlock.
	 *
	 * The fix: preload an empty table at "lgi.override.Gtk" so lgi skips
	 * loading the real override file (which calls gtk_init_check()).
	 * GTK still works fine without init - IconTheme and other non-display
	 * features work perfectly. */
	if (luaL_dostring(L,
		"package.loaded['lgi.override.Gtk'] = {}") != 0) {
		fprintf(stderr, "somewm: warning: failed to preload Gtk override: %s\n",
			lua_tostring(L, -1));
		lua_pop(L, 1);
	}
}

/* Search paths added via command line -L/--search */
#define MAX_SEARCH_PATHS 16
static const char *extra_search_paths[MAX_SEARCH_PATHS];
static int num_extra_search_paths = 0;

/* Custom config file path - set via -c/--config flag */
static const char *custom_confpath = NULL;
/* Set when user passed -c NONE / --config NONE: skip user config search and
 * load only the bundled default somewmrc.lua (akin to `nvim -u NONE`). */
static bool force_default_config = false;

void
luaA_set_confpath(const char *path)
{
	if (path && strcmp(path, "NONE") == 0) {
		force_default_config = true;
		custom_confpath = NULL;
		return;
	}
	force_default_config = false;
	custom_confpath = path;
}

void
luaA_add_search_paths(const char **paths, int count)
{
	for (int i = 0; i < count && num_extra_search_paths < MAX_SEARCH_PATHS; i++) {
		extra_search_paths[num_extra_search_paths++] = paths[i];
	}
}

/** Point a Lua state at every directory somewm loads modules from: the
 * development tree, the installed datadir unless SOMEWM_SKIP_INSTALLED_LUA=1,
 * any -L/--search paths, and the user library directory.
 *
 * Boot, the post-reload rebuild, and `--check` all call this, so what the
 * checker believes require() can find is what require() can actually find.
 */
static void
luaA_setup_package_paths(lua_State *L)
{
	const char *cur_path;
	const char *skip_installed = getenv("SOMEWM_SKIP_INSTALLED_LUA");
	const bool use_installed = !skip_installed || strcmp(skip_installed, "1") != 0;

	/* Add lua/ directory to package.path for require() support */
	lua_getglobal(L, "package");
	lua_getfield(L, -1, "path");
	cur_path = lua_tostring(L, -1);
	lua_pop(L, 1);

	/* Prepend development paths and, when enabled, the installed datadir. */
	lua_pushfstring(L,
		"./lua/?.lua;./lua/?/init.lua;./lua/lib/?.lua;./lua/lib/?/init.lua;%s%s",
		use_installed ?
			DATADIR "/somewm/lua/?.lua;" DATADIR "/somewm/lua/?/init.lua;"
			DATADIR "/somewm/lua/lib/?.lua;" DATADIR "/somewm/lua/lib/?/init.lua;" : "",
		cur_path);
	lua_setfield(L, -2, "path");

	/* Also set up package.cpath for C modules like lgi */
	lua_getfield(L, -1, "cpath");
	cur_path = lua_tostring(L, -1);
	lua_pop(L, 1);

	/* Keep the existing system C module paths in both modes. */
	lua_pushfstring(L,
		"./lua/?.so;./lua/lib/?.so;%s%s",
		use_installed ?
			DATADIR "/somewm/lua/?.so;" DATADIR "/somewm/lua/lib/?.so;" : "",
		cur_path);
	lua_setfield(L, -2, "cpath");

	/* Add extra search paths from -L/--search. The static array survives
	 * across reloads, so a rebuilt state gets them too. */
	for (int i = 0; i < num_extra_search_paths; i++) {
		const char *dir = extra_search_paths[i];

		lua_getfield(L, -1, "path");
		cur_path = lua_tostring(L, -1);
		lua_pop(L, 1);
		lua_pushfstring(L, "%s/?.lua;%s/?/init.lua;%s", dir, dir, cur_path);
		lua_setfield(L, -2, "path");

		lua_getfield(L, -1, "cpath");
		cur_path = lua_tostring(L, -1);
		lua_pop(L, 1);
		lua_pushfstring(L, "%s/?.so;%s", dir, cur_path);
		lua_setfield(L, -2, "cpath");
	}

	lua_pop(L, 1);  /* pop package table */

	/* Add user library directory (~/.local/share/somewm) to package.path.
	 * This allows users to install custom Lua libraries that are available
	 * to all their configs (AwesomeWM compatibility) */
	{
		const char *xdg_data_home = getenv("XDG_DATA_HOME");
		const char *home = getenv("HOME");
		const char *old_path;
		char user_data_dir[512];

		if (xdg_data_home && xdg_data_home[0] != '\0') {
			snprintf(user_data_dir, sizeof(user_data_dir), "%s/somewm", xdg_data_home);
		} else if (home && home[0] != '\0') {
			snprintf(user_data_dir, sizeof(user_data_dir), "%s/.local/share/somewm", home);
		} else {
			user_data_dir[0] = '\0';  /* No home directory found */
		}

		if (user_data_dir[0] != '\0') {
			lua_getglobal(L, "package");
			lua_getfield(L, -1, "path");
			old_path = lua_tostring(L, -1);
			lua_pop(L, 1);

			lua_pushfstring(L, "%s/?.lua;%s/?/init.lua;%s",
				user_data_dir, user_data_dir, old_path);
			lua_setfield(L, -2, "path");
			lua_pop(L, 1);  /* pop package table */
		}
	}
}

/** Put a directory at the front of package.path, so a module beside the config
 * wins over one from the search paths.
 *
 * The config load does this for the config's own directory, and the scanners
 * do it to the state they resolve against, so both agree on where a
 * config-local require() comes from.
 * \param L Lua state
 * \param dir Directory to prepend
 */
static void
luaA_prepend_module_dir(lua_State *L, const char *dir)
{
	const char *old_path;

	lua_getglobal(L, "package");
	lua_getfield(L, -1, "path");
	old_path = lua_tostring(L, -1);
	lua_pop(L, 1);

	lua_pushfstring(L, "%s/?.lua;%s/?/init.lua;%s", dir, dir, old_path);
	lua_setfield(L, -2, "path");
	lua_pop(L, 1);
}

/** Register everything a Lua state needs: the standard library, somewm's
 * search paths, and every somewm module and class.
 *
 * Boot (luaA_init) and the post-reload rebuild (luaA_create_fresh_state) both
 * run this, so there is one list instead of two that drift apart. Anything a
 * state needs belongs here; luaA_init keeps only the once-per-process work.
 */
static void
luaA_register_state(lua_State *L)
{
	/* Panic handler for unprotected errors (AwesomeWM API parity) */
	lua_atpanic(L, luaA_panic);

	/* Set error handling function */
	lualib_dofunction_on_error = luaA_dofunction_on_error;

	luaL_openlibs(L);

	/* Add AwesomeWM-compatible Lua extensions */
	luaA_fixups(L);

	/* Initialize the AwesomeWM object system (must precede any class setup) */
	luaA_object_setup(L);

	luaA_setup_package_paths(L);

	/* Register somewm Lua modules */
	luaA_signal_setup(L);
	key_class_setup(L);  /* AwesomeWM key object class */
	tag_class_setup(L);
	node_face_class_setup(L);
	window_class_setup(L);  /* Setup window base class first */
	client_class_setup(L);
	screen_class_setup(L);
	output_class_setup(L);
	luaA_drawable_setup(L);
	luaA_drawin_setup(L);
	layer_surface_class_setup(L);  /* Layer shell surface class */
	luaA_keybinding_setup(L);
	luaA_awesome_setup(L);
	luaA_root_setup(L);
	button_class_setup(L); /* Setup button class (AwesomeWM class system) */

	/* Setup selection classes (must be before selection_setup) */
	selection_getter_class_setup(L);
	selection_acquire_class_setup(L);
	selection_transfer_class_setup(L);
	selection_watcher_class_setup(L);
	selection_setup(L); /* Creates "selection" global from class globals */

	luaA_mouse_setup(L);
	luaA_ipc_setup(L);
	systray_item_class_setup(L);  /* SNI systray item class */

	/* Register D-Bus library (AwesomeWM compatibility) */
	luaA_registerlib(L, "dbus", awesome_dbus_lib);
	lua_pop(L, 1);  /* luaA_registerlib leaves table on stack */

	/* Setup keygrabber module (AwesomeWM pattern: global variable) */
	lua_newtable(L);  /* Create keygrabber module table */
	luaA_keygrabber_setup(L);
	lua_setglobal(L, "keygrabber");  /* keygrabber = module */

	/* Setup mousegrabber module (AwesomeWM pattern: global variable) */
	lua_newtable(L);  /* Create mousegrabber module table */
	luaA_mousegrabber_setup(L);
	lua_setglobal(L, "mousegrabber");  /* mousegrabber = module */

	/* Setup gesture module (somewm-specific: touchpad gesture bridge) */
	lua_newtable(L);
	luaA_gesture_setup(L);
	lua_setglobal(L, "_gesture");

	/* Setup keygrabber test helper (somewm-specific: inject for tests) */
	lua_newtable(L);
	luaA_keygrabber_test_setup(L);
	lua_setglobal(L, "_keygrabber");

	/* EWMH connects its class signals from xwaylandready(), once per process,
	 * and luaA_class_cleanup_all() wipes them before every rebuild. The flag
	 * avoids double-connecting when a reload precedes XWayland's first client,
	 * since xwaylandready() connects them itself and does not check. */
	if (globalconf.xwayland_ready_seen)
		ewmh_init_lua();
}

void
luaA_init(void)
{
	/* Initialize Lua state */
	globalconf_L = luaL_newstate();
	if (!globalconf_L) {
		fprintf(stderr, "somewm: failed to create Lua state\n");
		return;
	}

	/* Initialize globalconf structure. Boot only: the arrays it clears hold
	 * clients, tags and screens that have to survive a reload. */
	globalconf_init(globalconf_L);

	/* Keep globalconf_L in sync with globalconf.L for legacy code */
	globalconf_L = globalconf.L;

	luaA_register_state(globalconf_L);

	log_info("Lua %s initialized", LUA_VERSION);
}

/** Accumulate a startup error message (AwesomeWM pattern)
 * \param err Error message to accumulate
 */
static void
luaA_startup_error(const char *err)
{
	/* Add separator if there are existing errors */
	if (globalconf.load.startup_errors.len > 0)
		buffer_addsl(&globalconf.load.startup_errors, "\n\n");

	/* Append the new error */
	buffer_adds(&globalconf.load.startup_errors, err);
}

/** Free what the last config load reported and leave it empty. */
static void
luaA_load_report_wipe(void)
{
	buffer_wipe(&globalconf.load.startup_errors);
	free(globalconf.load.x11_fallback.config_path);
	free(globalconf.load.x11_fallback.pattern_desc);
	free(globalconf.load.x11_fallback.suggestion);
	free(globalconf.load.x11_fallback.line_content);
	p_clear(&globalconf.load.x11_fallback, 1);
}

/** Error handler for lua_pcall (AwesomeWM pattern)
 * This is called when a Lua error occurs during protected calls.
 * It emits debug::error signal and adds a traceback to the error message.
 * \param L Lua state
 * \return Number of return values (1 = error message with traceback)
 */
static int
luaA_dofunction_on_error(lua_State *L)
{
	/* Convert error to string to prevent follow-up errors (AwesomeWM pattern) */
	if (!lua_isstring(L, -1)) {
		lua_pushliteral(L, "(error object is not a string)");
		lua_remove(L, -2);
	}

	/* Duplicate error string for signal emission */
	lua_pushvalue(L, -1);

	/* Emit debug::error signal (AwesomeWM pattern)
	 * This allows naughty to catch and display errors */
	luaA_emit_signal_global_with_stack(L, "debug::error", 1);

	/* Add traceback using debug.traceback */
	lua_getglobal(L, "debug");
	if (lua_istable(L, -1)) {
		lua_getfield(L, -1, "traceback");
		if (lua_isfunction(L, -1)) {
			lua_pushvalue(L, -3);  /* Push original error */
			lua_pushinteger(L, 2);  /* Skip this function and caller */
			/* Use pcall for safety - debug.traceback could fail */
			if (lua_pcall(L, 2, 1, 0) == 0) {
				lua_remove(L, -2);      /* Remove debug table */
				return 1;               /* Return error with traceback */
			}
			/* If traceback itself failed, pop the error and fall through */
			lua_pop(L, 1);
		}
		lua_pop(L, 1);  /* Pop traceback function or non-function */
	}
	lua_pop(L, 1);  /* Pop debug table or nil */

	/* Fallback: return original error if debug.traceback not available or failed */
	return 1;
}

/** SIGALRM handler for config loading timeout.
 * Uses siglongjmp to forcefully abort - lua_sethook doesn't work reliably with LuaJIT.
 * \param signo Signal number (unused)
 */
static void
config_timeout_handler(int signo)
{
	(void)signo;
	config_timeout_fired = 1;
	/* Debug: write directly to stderr (signal-safe) */
	(void)!write(STDERR_FILENO, "\n*** CONFIG TIMEOUT - ABORTING ***\n", 35);

	/* Use siglongjmp to forcefully abort config loading.
	 * This is more reliable than lua_sethook which doesn't work well with LuaJIT. */
	if (config_timeout_jmp_valid) {
		siglongjmp(config_timeout_jmp, 1);
	}
}

/** Pattern severity levels for config scanner */
typedef enum {
	SEVERITY_INFO,      /* May not work, but won't break config */
	SEVERITY_WARNING,   /* Needs Wayland alternative */
	SEVERITY_CRITICAL   /* Will fail or hang on Wayland */
} x11_severity_t;

/** X11-specific patterns that may cause issues on Wayland.
 * These patterns are scanned BEFORE executing config to prevent hangs,
 * and can also be used with `somewm --check` for config analysis.
 */
typedef struct {
	const char *pattern;      /* Simple substring to search for */
	const char *description;  /* Human-readable description */
	const char *suggestion;   /* How to fix it */
	x11_severity_t severity;  /* How serious the issue is */
} x11_pattern_t;

/* Where the long-form explanations live. Update the version on a backport. */
#define SOMEWM_DOCS_MIGRATING "https://somewm.org/docs/1.4/getting-started/migrating"
#define SOMEWM_DOCS_CUSTOM_WIDGETS "https://somewm.org/docs/guides/custom-widgets"
#define SOMEWM_DOCS_ANIMATION "https://somewm.org/docs/guides/animation"
#define SOMEWM_DOCS_BGIMAGE "https://somewm.org/docs/guides/wibar-background-image"
#define SOMEWM_DOCS_SHADOWS "https://somewm.org/docs/reference/shadows"
#define SOMEWM_DOCS_NAUGHTY_REMOVED "https://somewm.org/docs/reference/naughty#removed-functions"
#define SOMEWM_DOCS_REMOVED_21 "https://somewm.org/docs/reference/deviations#removed-apis-and-properties"
#define SOMEWM_DOCS_WIDGET_RESTRICTIONS "https://somewm.org/docs/reference/deviations#widget-restrictions"
#define SOMEWM_DOCS_UPGRADING_21_VISUAL "https://somewm.org/docs/getting-started/upgrading-from-2.0#what-you-will-see"
#define SOMEWM_DOCS_UPGRADING_20_LIFECYCLE "https://somewm.org/docs/2.0/getting-started/upgrading-from-1.4#client-lifecycle-handlers"
#define SOMEWM_DOCS_UPGRADING_20_MODULES "https://somewm.org/docs/2.0/getting-started/upgrading-from-1.4#wallpapers-modules-and-helper-functions"
#define SOMEWM_DOCS_UPGRADING_20_API_LEVEL "https://somewm.org/docs/2.0/getting-started/upgrading-from-1.4#api-levels-and-less-common-aliases"
#define SOMEWM_DOCS_UPGRADING_20_OTHER "https://somewm.org/docs/2.0/getting-started/upgrading-from-1.4#other-removed-apis"
#define SOMEWM_DOCS_UPGRADING_20_ALIASES "https://somewm.org/docs/2.0/getting-started/upgrading-from-1.4#removed-deprecated-aliases"

static bool
str_ends_with(const char *str, const char *suffix)
{
	size_t slen = strlen(str);
	size_t suflen = strlen(suffix);
	return slen >= suflen && strcmp(str + slen - suflen, suffix) == 0;
}

/** Documentation URL for a pattern, or NULL if it has no section.
 * Keyed on the description so quote and spelling variants share an entry.
 * \param description Pattern description
 * \return Full documentation URL, or NULL
 */
static const char *
pattern_doc_url(const char *description)
{
	static const struct { const char *desc, *url; } docs[] = {
		{"lgi.require(\"Gtk\") - GTK loading (partially mitigated)", SOMEWM_DOCS_MIGRATING "#gtkgdk-via-lgi"},
		{"lgi.require('Gtk') - GTK loading (partially mitigated)", SOMEWM_DOCS_MIGRATING "#gtkgdk-via-lgi"},
		{"lgi.require(\"Gdk\") - GDK initialization deadlock", SOMEWM_DOCS_MIGRATING "#gtkgdk-via-lgi"},
		{"lgi.require('Gdk') - GDK initialization deadlock", SOMEWM_DOCS_MIGRATING "#gtkgdk-via-lgi"},
		{"Gtk.Application - GTK app inside the compositor", SOMEWM_DOCS_MIGRATING "#running-a-gtk-app"},
		{"Gtk.main() - GTK main loop inside the compositor", SOMEWM_DOCS_MIGRATING "#running-a-gtk-app"},
		{"Gtk.IconTheme.get_default() - returns nil", SOMEWM_DOCS_MIGRATING "#icon-theme-lookups"},
		{"xrdb Xresources loading", SOMEWM_DOCS_MIGRATING "#xresources-and-xrdb"},
		{"awesome.get_xproperty() - not defined", SOMEWM_DOCS_MIGRATING "#x11-properties"},
		{"awesome.set_xproperty() - not defined", SOMEWM_DOCS_MIGRATING "#x11-properties"},
		{"awesome.register_xproperty() - does nothing", SOMEWM_DOCS_MIGRATING "#x11-properties"},
		/* Removed in 2.0: specific sections */
		{"awesome.api_level - removed in somewm 2.0", SOMEWM_DOCS_UPGRADING_20_API_LEVEL},
		{"naughty.notify() - removed in somewm 2.0", SOMEWM_DOCS_NAUGHTY_REMOVED},
		{"naughty.suspend() - removed in somewm 2.0", SOMEWM_DOCS_NAUGHTY_REMOVED},
		{"naughty.resume() - removed in somewm 2.0", SOMEWM_DOCS_NAUGHTY_REMOVED},
		{"naughty.toggle() - removed in somewm 2.0", SOMEWM_DOCS_NAUGHTY_REMOVED},
		{"naughty.is_suspended() - removed in somewm 2.0", SOMEWM_DOCS_NAUGHTY_REMOVED},
		{"naughty.destroy() - removed in somewm 2.0", SOMEWM_DOCS_NAUGHTY_REMOVED},
		{"naughty.getById() - removed in somewm 2.0", SOMEWM_DOCS_NAUGHTY_REMOVED},
		{"naughty.reset_timeout() - removed in somewm 2.0", SOMEWM_DOCS_NAUGHTY_REMOVED},
		{"naughty.replace_text() - removed in somewm 2.0", SOMEWM_DOCS_NAUGHTY_REMOVED},
		{"client 'manage' signal - removed in somewm 2.0", SOMEWM_DOCS_UPGRADING_20_LIFECYCLE},
		{"client 'unmanage' signal - removed in somewm 2.0", SOMEWM_DOCS_UPGRADING_20_LIFECYCLE},
		{"_key module - removed in somewm 2.0", SOMEWM_DOCS_UPGRADING_20_OTHER},
		{"add_signal() - removed in somewm 2.0", SOMEWM_DOCS_UPGRADING_20_OTHER},
		{"awful.ipc.remove_subscriber - removed in somewm 2.0", SOMEWM_DOCS_UPGRADING_20_OTHER},
		{"gears.debug.deprecate_class - removed in somewm 2.0", SOMEWM_DOCS_UPGRADING_20_OTHER},
		{"naughty.notificationClosedReason - removed in somewm 2.0", SOMEWM_DOCS_UPGRADING_20_ALIASES},
		{"dismissedByUser - removed in somewm 2.0", SOMEWM_DOCS_UPGRADING_20_ALIASES},
		{"dismissedByCommand - removed in somewm 2.0", SOMEWM_DOCS_UPGRADING_20_ALIASES},
		{"client 'marked' signal - removed in somewm 2.0", SOMEWM_DOCS_UPGRADING_20_ALIASES},
		{"client 'unmarked' signal - removed in somewm 2.0", SOMEWM_DOCS_UPGRADING_20_ALIASES},
		{"awful.screen.getdistance_sq - removed in somewm 2.0", SOMEWM_DOCS_UPGRADING_20_ALIASES},
		{"awful.screen.padding - removed in somewm 2.0", SOMEWM_DOCS_UPGRADING_20_ALIASES},
		{"awful.mouse.client.dragtotag - removed in somewm 2.0", SOMEWM_DOCS_UPGRADING_20_ALIASES},
		{"awful.mouse.client.corner - removed in somewm 2.0", SOMEWM_DOCS_UPGRADING_20_ALIASES},
		{"awful.mouse.client_under_pointer - removed in somewm 2.0", SOMEWM_DOCS_UPGRADING_20_ALIASES},
		{"awful.key.execute - removed in somewm 2.0", SOMEWM_DOCS_UPGRADING_20_ALIASES},
		{"menubar.get() - removed in somewm 2.0", SOMEWM_DOCS_UPGRADING_20_ALIASES},
		{"recolor_titlebar_normal - removed in somewm 2.0", SOMEWM_DOCS_UPGRADING_20_ALIASES},
		{"recolor_titlebar_focus - removed in somewm 2.0", SOMEWM_DOCS_UPGRADING_20_ALIASES},
		{"gears.filesystem.mkdir - removed in somewm 2.0", SOMEWM_DOCS_UPGRADING_20_ALIASES},
		{"gears.filesystem.get_dir - removed in somewm 2.0", SOMEWM_DOCS_UPGRADING_20_ALIASES},
		{"wibox.layout.ratio:ajust_ratio - removed in somewm 2.0", SOMEWM_DOCS_UPGRADING_20_ALIASES},
		{"wibox.layout.ratio:ajust_widget_ratio - removed in somewm 2.0", SOMEWM_DOCS_UPGRADING_20_ALIASES},
		{"wibox.layout.grid:get_dimension() - removed in somewm 2.0", SOMEWM_DOCS_UPGRADING_20_ALIASES},
		/* Removed in 2.1: custom widgets and animation */
		{"widget :fit() method - removed in somewm 2.1", SOMEWM_DOCS_CUSTOM_WIDGETS},
		{"widget :draw() method - removed in somewm 2.1", SOMEWM_DOCS_CUSTOM_WIDGETS},
		{"widget :layout() method - removed in somewm 2.1", SOMEWM_DOCS_CUSTOM_WIDGETS},
		{"widget :before_draw_children() method - removed in somewm 2.1", SOMEWM_DOCS_CUSTOM_WIDGETS},
		{"widget :after_draw_children() method - removed in somewm 2.1", SOMEWM_DOCS_CUSTOM_WIDGETS},
		{"awesome.start_animation - removed in somewm 2.1", SOMEWM_DOCS_ANIMATION},
		{"carousel.scroll_duration - removed in somewm 2.1", SOMEWM_DOCS_ANIMATION},
		{"somewm.layout_animation.easing - removed in somewm 2.1", SOMEWM_DOCS_ANIMATION},
		/* Changed in 2.0.1 and 2.1 */
		{"shape_bounding - ignored in somewm 2.1", SOMEWM_DOCS_UPGRADING_21_VISUAL},
		{"shape_clip - ignored in somewm 2.1", SOMEWM_DOCS_UPGRADING_21_VISUAL},
		{"shape_input - ignored in somewm 2.1", SOMEWM_DOCS_UPGRADING_21_VISUAL},
		{"client_shape_bounding - always nil in somewm 2.1", SOMEWM_DOCS_UPGRADING_21_VISUAL},
		{"client_shape_clip - always nil in somewm 2.1", SOMEWM_DOCS_UPGRADING_21_VISUAL},
		{"client_shape_input - removed in 1.4.3 and always nil", SOMEWM_DOCS_UPGRADING_21_VISUAL},
		{"shadow clip_directional - ignored since somewm 2.0.1", SOMEWM_DOCS_SHADOWS},
		{"beautiful.shadow_clip - ignored since somewm 2.0.1", SOMEWM_DOCS_SHADOWS},
		{"bgimage function - not drawn in somewm 2.1", SOMEWM_DOCS_BGIMAGE},
		{"textbox wrap = \"char\" - wraps at words in somewm 2.1", SOMEWM_DOCS_WIDGET_RESTRICTIONS},
		{"wibox.container.tile - draws one copy in somewm 2.1", SOMEWM_DOCS_WIDGET_RESTRICTIONS},
		{"wibox.container.rotate - behavior changed in somewm 2.1", SOMEWM_DOCS_WIDGET_RESTRICTIONS},
		{"wibox.container.mirror - behavior changed in somewm 2.1", SOMEWM_DOCS_WIDGET_RESTRICTIONS},
		{"somewm.layout_animation - deprecated in somewm 2.1", SOMEWM_DOCS_ANIMATION},
		{NULL, NULL}
	};
	int i;

	for (i = 0; docs[i].desc; i++)
		if (strcmp(description, docs[i].desc) == 0)
			return docs[i].url;

	if (str_ends_with(description, " - removed in somewm 2.1"))
		return SOMEWM_DOCS_REMOVED_21;
	if (str_ends_with(description, " - removed in somewm 2.0"))
		return SOMEWM_DOCS_UPGRADING_20_MODULES;

	return NULL;
}

static const x11_pattern_t x11_patterns[] = {
	/* === CRITICAL: Will fail or hang === */

	/* Only register_xproperty is bound, as a no-op. get and set are not, so
	 * calling either raises and the whole config fails to load. */
	{"awesome.get_xproperty", "awesome.get_xproperty() - not defined",
	 "Calling it aborts the config. For restart detection use awesome.startup",
	 SEVERITY_CRITICAL},
	{"awesome.set_xproperty", "awesome.set_xproperty() - not defined",
	 "Calling it aborts the config. For restart detection use awesome.startup",
	 SEVERITY_CRITICAL},
	{"awesome.register_xproperty", "awesome.register_xproperty() - does nothing",
	 "It is a no-op stub. Remove it, X11 properties don't exist on Wayland",
	 SEVERITY_WARNING},

	/* Blocking X11 tool calls that will hang */
	{"io.popen(\"xrandr", "io.popen with xrandr (blocks)",
	 "Use screen:geometry() or screen.outputs instead", SEVERITY_CRITICAL},
	{"io.popen('xrandr", "io.popen with xrandr (blocks)",
	 "Use screen:geometry() or screen.outputs instead", SEVERITY_CRITICAL},
	{"io.popen(\"xwininfo", "io.popen with xwininfo (blocks)",
	 "Use client.geometry or mouse.coords instead", SEVERITY_CRITICAL},
	{"io.popen('xwininfo", "io.popen with xwininfo (blocks)",
	 "Use client.geometry or mouse.coords instead", SEVERITY_CRITICAL},
	{"io.popen(\"xdotool", "io.popen with xdotool (blocks)",
	 "Use awful.spawn or client:send_key() instead", SEVERITY_CRITICAL},
	{"io.popen('xdotool", "io.popen with xdotool (blocks)",
	 "Use awful.spawn or client:send_key() instead", SEVERITY_CRITICAL},
	{"io.popen(\"xprop", "io.popen with xprop (blocks)",
	 "Use client.class or client.instance instead", SEVERITY_CRITICAL},
	{"io.popen('xprop", "io.popen with xprop (blocks)",
	 "Use client.class or client.instance instead", SEVERITY_CRITICAL},
	{"io.popen(\"xrdb", "io.popen with xrdb (blocks)",
	 "Use beautiful.xresources.get_current_theme() instead", SEVERITY_CRITICAL},
	{"io.popen('xrdb", "io.popen with xrdb (blocks)",
	 "Use beautiful.xresources.get_current_theme() instead", SEVERITY_CRITICAL},

	/* os.execute blocks even harder */
	{"os.execute(\"xrandr", "os.execute with xrandr (blocks)",
	 "Use awful.spawn.easy_async instead", SEVERITY_CRITICAL},
	{"os.execute('xrandr", "os.execute with xrandr (blocks)",
	 "Use awful.spawn.easy_async instead", SEVERITY_CRITICAL},
	{"os.execute(\"xdotool", "os.execute with xdotool (blocks)",
	 "Use awful.spawn or client:send_key() instead", SEVERITY_CRITICAL},
	{"os.execute('xdotool", "os.execute with xdotool (blocks)",
	 "Use awful.spawn or client:send_key() instead", SEVERITY_CRITICAL},

	/* Shell subcommand patterns in strings */
	{"$(xrandr", "shell subcommand with xrandr",
	 "Use screen:geometry() or screen.outputs instead", SEVERITY_CRITICAL},
	{"`xrandr", "shell subcommand with xrandr",
	 "Use screen:geometry() or screen.outputs instead", SEVERITY_CRITICAL},
	{"$(xwininfo", "shell subcommand with xwininfo",
	 "Use client.geometry or mouse.coords instead", SEVERITY_CRITICAL},
	{"`xwininfo", "shell subcommand with xwininfo",
	 "Use client.geometry or mouse.coords instead", SEVERITY_CRITICAL},
	{"$(xdotool", "shell subcommand with xdotool",
	 "Use awful.spawn or client:send_key() instead", SEVERITY_CRITICAL},
	{"`xdotool", "shell subcommand with xdotool",
	 "Use awful.spawn or client:send_key() instead", SEVERITY_CRITICAL},
	{"$(xprop", "shell subcommand with xprop",
	 "Use client.class or client.instance instead", SEVERITY_CRITICAL},
	{"`xprop", "shell subcommand with xprop",
	 "Use client.class or client.instance instead", SEVERITY_CRITICAL},

	/* GTK/GDK loading via LGI - display init during config load.
	 * GTK: somewm preloads empty lgi.override.Gtk to prevent deadlock,
	 *       but display-dependent GTK features won't work.
	 * GDK: no mitigation exists, will deadlock. */
	{"lgi.require(\"Gtk", "lgi.require(\"Gtk\") - GTK loading (partially mitigated)",
	 "somewm prevents the deadlock, but display-dependent GTK features won't work", SEVERITY_WARNING},
	{"lgi.require('Gtk", "lgi.require('Gtk') - GTK loading (partially mitigated)",
	 "somewm prevents the deadlock, but display-dependent GTK features won't work", SEVERITY_WARNING},
	/* Closing quote included: GdkPixbuf loads images and opens no display. */
	{"lgi.require(\"Gdk\"", "lgi.require(\"Gdk\") - GDK initialization deadlock",
	 "GDK connects to the display server, which is this process, so it hangs whenever it runs. Use GdkPixbuf, or spawn a separate process", SEVERITY_CRITICAL},
	{"lgi.require('Gdk'", "lgi.require('Gdk') - GDK initialization deadlock",
	 "GDK connects to the display server, which is this process, so it hangs whenever it runs. Use GdkPixbuf, or spawn a separate process", SEVERITY_CRITICAL},

	/* A GTK application runs its own main loop. Started from inside the
	 * compositor it never returns, so the compositor stops dispatching and
	 * only a power cycle gets the session back. */
	{"Gtk.Application(", "Gtk.Application - GTK app inside the compositor",
	 "Its main loop never returns and freezes the compositor. Spawn the app as a separate process", SEVERITY_CRITICAL},
	{"Gtk.Application.new", "Gtk.Application - GTK app inside the compositor",
	 "Its main loop never returns and freezes the compositor. Spawn the app as a separate process", SEVERITY_CRITICAL},
	{"Gtk.main()", "Gtk.main() - GTK main loop inside the compositor",
	 "It never returns and freezes the compositor. Spawn the app as a separate process", SEVERITY_CRITICAL},

	/* get_default() needs gtk_init, which we stub out to avoid the deadlock
	 * above, so it returns nil and every icon lookup through it fails. */
	{"IconTheme.get_default", "Gtk.IconTheme.get_default() - returns nil",
	 "It needs gtk_init, which the compositor stubs out. Use Gtk.IconTheme.new() with set_custom_theme()", SEVERITY_WARNING},

	/* === WARNING: Needs Wayland alternative === */

	/* Screenshot tools (start of string or mid-command) */
	{"\"maim", "maim screenshot tool",
	 "Use awful.screenshot or grim instead", SEVERITY_WARNING},
	{"'maim", "maim screenshot tool",
	 "Use awful.screenshot or grim instead", SEVERITY_WARNING},
	{" maim ", "maim screenshot tool",
	 "Use awful.screenshot or grim instead", SEVERITY_WARNING},
	{"\"scrot", "scrot screenshot tool",
	 "Use awful.screenshot or grim instead", SEVERITY_WARNING},
	{"'scrot", "scrot screenshot tool",
	 "Use awful.screenshot or grim instead", SEVERITY_WARNING},
	{" scrot ", "scrot screenshot tool",
	 "Use awful.screenshot or grim instead", SEVERITY_WARNING},
	{"\"import ", "ImageMagick import (screenshot)",
	 "Use awful.screenshot or grim instead", SEVERITY_WARNING},
	{"'import ", "ImageMagick import (screenshot)",
	 "Use awful.screenshot or grim instead", SEVERITY_WARNING},
	{"\"flameshot", "flameshot screenshot tool",
	 "Use awful.screenshot, grim, or flameshot with XDG portal", SEVERITY_WARNING},
	{"'flameshot", "flameshot screenshot tool",
	 "Use awful.screenshot, grim, or flameshot with XDG portal", SEVERITY_WARNING},

	/* Clipboard tools (start of string or piped) */
	{"\"xclip", "xclip clipboard tool",
	 "Use wl-copy/wl-paste instead", SEVERITY_WARNING},
	{"'xclip", "xclip clipboard tool",
	 "Use wl-copy/wl-paste instead", SEVERITY_WARNING},
	{"| xclip", "xclip clipboard tool",
	 "Use wl-copy/wl-paste instead", SEVERITY_WARNING},
	{" xclip ", "xclip clipboard tool",
	 "Use wl-copy/wl-paste instead", SEVERITY_WARNING},
	{"\"xsel", "xsel clipboard tool",
	 "Use wl-copy/wl-paste instead", SEVERITY_WARNING},
	{"'xsel", "xsel clipboard tool",
	 "Use wl-copy/wl-paste instead", SEVERITY_WARNING},
	{"| xsel", "xsel clipboard tool",
	 "Use wl-copy/wl-paste instead", SEVERITY_WARNING},

	/* Display/input tools used async */
	/* Bare form, like the other tools: io.popen("xrdb is covered above, but
	 * os.execute("xrdb and a plain spawn were not. */
	{"\"xrdb", "xrdb Xresources loading",
	 "Xresources are X11-only. Use beautiful.xresources or your terminal's own config", SEVERITY_WARNING},
	{"'xrdb", "xrdb Xresources loading",
	 "Xresources are X11-only. Use beautiful.xresources or your terminal's own config", SEVERITY_WARNING},
	/* Trailing space: bare "xset matches "xsettingsd, a different program. */
	{"\"xset ", "xset display settings",
	 "Most settings are handled by compositor or wlr-randr", SEVERITY_WARNING},
	{"'xset ", "xset display settings",
	 "Most settings are handled by compositor or wlr-randr", SEVERITY_WARNING},
	/* XSETTINGS is an X11 protocol, so the daemon has nothing to talk to.
	 * Trailing space to catch the spawn, not a path or a local of that name. */
	{"\"xsettingsd ", "xsettingsd XSETTINGS daemon",
	 "XSETTINGS is X11-only. Use gsettings or gtk config files", SEVERITY_WARNING},
	{"'xsettingsd ", "xsettingsd XSETTINGS daemon",
	 "XSETTINGS is X11-only. Use gsettings or gtk config files", SEVERITY_WARNING},
	{"\"xinput", "xinput device settings",
	 "Use compositor input settings or libinput config", SEVERITY_WARNING},
	{"'xinput", "xinput device settings",
	 "Use compositor input settings or libinput config", SEVERITY_WARNING},
	{"\"xmodmap", "xmodmap keyboard settings",
	 "Use xkb_options in compositor config", SEVERITY_WARNING},
	{"'xmodmap", "xmodmap keyboard settings",
	 "Use xkb_options in compositor config", SEVERITY_WARNING},
	{"\"setxkbmap", "setxkbmap keyboard layout",
	 "Use awful.keyboard.set_layouts() or compositor config", SEVERITY_WARNING},
	{"'setxkbmap", "setxkbmap keyboard layout",
	 "Use awful.keyboard.set_layouts() or compositor config", SEVERITY_WARNING},

	/* Spawn tools that won't work */
	{"\"xdg-screensaver", "xdg-screensaver",
	 "Use swayidle or compositor idle settings", SEVERITY_WARNING},
	{"'xdg-screensaver", "xdg-screensaver",
	 "Use swayidle or compositor idle settings", SEVERITY_WARNING},

	/* === INFO: May not work, usually harmless === */

	/* Compositor references (no-op on Wayland - built-in) */
	{"\"picom", "picom compositor",
	 "Compositing is built into Wayland, remove picom references", SEVERITY_INFO},
	{"'picom", "picom compositor",
	 "Compositing is built into Wayland, remove picom references", SEVERITY_INFO},
	{"\"compton", "compton compositor",
	 "Compositing is built into Wayland, remove compton references", SEVERITY_INFO},
	{"'compton", "compton compositor",
	 "Compositing is built into Wayland, remove compton references", SEVERITY_INFO},

	/* Tray tools (layer-shell based trays work differently) */
	{"\"stalonetray", "stalonetray system tray",
	 "Wayland has no XEmbed; use waybar or compositor tray", SEVERITY_INFO},
	{"'stalonetray", "stalonetray system tray",
	 "Wayland has no XEmbed; use waybar or compositor tray", SEVERITY_INFO},
	{"\"trayer", "trayer system tray",
	 "Wayland has no XEmbed; use waybar or compositor tray", SEVERITY_INFO},
	{"'trayer", "trayer system tray",
	 "Wayland has no XEmbed; use waybar or compositor tray", SEVERITY_INFO},

	/* Theming tools that read X resources */
	{"\"lxappearance", "lxappearance GTK theme tool",
	 "GTK themes work, but use gsettings or gtk config files", SEVERITY_INFO},
	{"'lxappearance", "lxappearance GTK theme tool",
	 "GTK themes work, but use gsettings or gtk config files", SEVERITY_INFO},
	{"\"qt5ct", "qt5ct Qt theme tool",
	 "Qt5/6 themes work, but configure via qt5ct/qt6ct config", SEVERITY_INFO},
	{"'qt5ct", "qt5ct Qt theme tool",
	 "Qt5/6 themes work, but configure via qt5ct/qt6ct config", SEVERITY_INFO},

	/* X11-only utilities that silently fail */
	{"\"xhost", "xhost X11 access control",
	 "Wayland has different security model, remove xhost", SEVERITY_INFO},
	{"'xhost", "xhost X11 access control",
	 "Wayland has different security model, remove xhost", SEVERITY_INFO},
	{"\"xauth", "xauth X11 authentication",
	 "Wayland uses different auth, remove xauth", SEVERITY_INFO},
	{"'xauth", "xauth X11 authentication",
	 "Wayland uses different auth, remove xauth", SEVERITY_INFO},

	{NULL, NULL, NULL, 0}
};

/* Removed and changed API patterns scanned only by `somewm --check`.
 * The startup prescan keeps reading x11_patterns alone so these entries
 * never print the X11 hang banner or raise the X11 fallback notification. */
static const x11_pattern_t compat_patterns[] = {
	/* === Removed in somewm 2.0: modules, globals, and redirect shims === */
	{"awesome.api_level", "awesome.api_level - removed in somewm 2.0",
	 "Remove api_level checks; somewm 2.0 fixed behaviors at level 4",
	 SEVERITY_WARNING},
	{"gears.wallpaper", "gears.wallpaper - removed in somewm 2.0",
	 "Use awful.wallpaper instead", SEVERITY_CRITICAL},
	{"root.wallpaper_cache", "root.wallpaper_cache - removed in somewm 2.0",
	 "Use awful.wallpaper instead", SEVERITY_CRITICAL},
	{"awful.util", "awful.util - removed in somewm 2.0",
	 "Use gears.* or awful.* equivalents (awful.spawn, gears.table.join, gears.filesystem)",
	 SEVERITY_CRITICAL},
	/* Dot and require forms avoid matching the "awful.rules" rule-source string. */
	{"awful.rules.", "awful.rules - removed in somewm 2.0",
	 "Use ruled.client instead", SEVERITY_CRITICAL},
	{"require(\"awful.rules\")", "awful.rules - removed in somewm 2.0",
	 "Use ruled.client instead", SEVERITY_CRITICAL},
	{"require('awful.rules')", "awful.rules - removed in somewm 2.0",
	 "Use ruled.client instead", SEVERITY_CRITICAL},
	{"awful.wibox", "awful.wibox - removed in somewm 2.0",
	 "Use awful.wibar instead", SEVERITY_CRITICAL},
	{"awful.ewmh", "awful.ewmh - removed in somewm 2.0",
	 "Use awful.permissions instead", SEVERITY_CRITICAL},
	{"awful.widget.graph", "awful.widget.graph - removed in somewm 2.0",
	 "Use wibox.widget.graph instead", SEVERITY_CRITICAL},
	{"awful.widget.progressbar", "awful.widget.progressbar - removed in somewm 2.0",
	 "Use wibox.widget.progressbar instead", SEVERITY_CRITICAL},
	{"awful.widget.textclock", "awful.widget.textclock - removed in somewm 2.0",
	 "Use wibox.widget.textclock instead", SEVERITY_CRITICAL},
	{"wibox.widget.background", "wibox.widget.background - removed in somewm 2.0",
	 "Use wibox.container.background instead", SEVERITY_CRITICAL},
	{"wibox.layout.margin", "wibox.layout.margin - removed in somewm 2.0",
	 "Use wibox.container.margin instead", SEVERITY_CRITICAL},
	{"wibox.layout.constraint", "wibox.layout.constraint - removed in somewm 2.0",
	 "Use wibox.container.constraint instead", SEVERITY_CRITICAL},
	{"wibox.layout.scroll", "wibox.layout.scroll - removed in somewm 2.0",
	 "Use wibox.container.scroll instead", SEVERITY_CRITICAL},
	{"wibox.layout.mirror", "wibox.layout.mirror - removed in somewm 2.0",
	 "Use wibox.container.mirror instead", SEVERITY_CRITICAL},
	{"wibox.layout.rotate", "wibox.layout.rotate - removed in somewm 2.0",
	 "Use wibox.container.rotate instead", SEVERITY_CRITICAL},

	/* === Removed in somewm 2.0: naughty.core functions and constants === */
	{"naughty.notify", "naughty.notify() - removed in somewm 2.0",
	 "Use naughty.notification({ title = ..., message = ... }) instead",
	 SEVERITY_CRITICAL},
	/* Opening paren avoids matching the live naughty.suspended property. */
	{"naughty.suspend(", "naughty.suspend() - removed in somewm 2.0",
	 "Set naughty.suspended = true instead", SEVERITY_CRITICAL},
	{"naughty.resume(", "naughty.resume() - removed in somewm 2.0",
	 "Set naughty.suspended = false instead", SEVERITY_CRITICAL},
	{"naughty.toggle(", "naughty.toggle() - removed in somewm 2.0",
	 "Use naughty.suspended = not naughty.suspended instead",
	 SEVERITY_CRITICAL},
	{"naughty.is_suspended", "naughty.is_suspended() - removed in somewm 2.0",
	 "Read naughty.suspended instead", SEVERITY_CRITICAL},
	/* Opening paren avoids matching naughty.destroy_all_notifications. */
	{"naughty.destroy(", "naughty.destroy() - removed in somewm 2.0",
	 "Call n:destroy(reason) on the notification object instead",
	 SEVERITY_CRITICAL},
	{"naughty.getById", "naughty.getById() - removed in somewm 2.0",
	 "Use naughty.get_by_id(id) instead", SEVERITY_CRITICAL},
	{"naughty.reset_timeout(", "naughty.reset_timeout() - removed in somewm 2.0",
	 "Call n:reset_timeout(t) on the notification object instead",
	 SEVERITY_CRITICAL},
	{"naughty.replace_text", "naughty.replace_text() - removed in somewm 2.0",
	 "Set n.title and n.message on the notification object instead",
	 SEVERITY_CRITICAL},
	{"naughty.notificationClosedReason", "naughty.notificationClosedReason - removed in somewm 2.0",
	 "Use naughty.notification_closed_reason instead", SEVERITY_CRITICAL},
	{"dismissedByUser", "dismissedByUser - removed in somewm 2.0",
	 "Use naughty.notification_closed_reason.dismissed_by_user instead",
	 SEVERITY_WARNING},
	{"dismissedByCommand", "dismissedByCommand - removed in somewm 2.0",
	 "Use naughty.notification_closed_reason.dismissed_by_command instead",
	 SEVERITY_WARNING},

	/* === Removed in somewm 2.0: client signals === */
	{"connect_signal(\"manage\"", "client 'manage' signal - removed in somewm 2.0",
	 "Use client.connect_signal(\"request::manage\", ...) instead",
	 SEVERITY_WARNING},
	{"connect_signal('manage'", "client 'manage' signal - removed in somewm 2.0",
	 "Use client.connect_signal(\"request::manage\", ...) instead",
	 SEVERITY_WARNING},
	{"connect_signal(\"unmanage\"", "client 'unmanage' signal - removed in somewm 2.0",
	 "Use client.connect_signal(\"request::unmanage\", ...) instead",
	 SEVERITY_WARNING},
	{"connect_signal('unmanage'", "client 'unmanage' signal - removed in somewm 2.0",
	 "Use client.connect_signal(\"request::unmanage\", ...) instead",
	 SEVERITY_WARNING},
	{"connect_signal(\"marked\"", "client 'marked' signal - removed in somewm 2.0",
	 "Connect to \"property::marked\" and check c.marked instead",
	 SEVERITY_WARNING},
	{"connect_signal('marked'", "client 'marked' signal - removed in somewm 2.0",
	 "Connect to \"property::marked\" and check c.marked instead",
	 SEVERITY_WARNING},
	{"connect_signal(\"unmarked\"", "client 'unmarked' signal - removed in somewm 2.0",
	 "Connect to \"property::marked\" and check c.marked instead",
	 SEVERITY_WARNING},
	{"connect_signal('unmarked'", "client 'unmarked' signal - removed in somewm 2.0",
	 "Connect to \"property::marked\" and check c.marked instead",
	 SEVERITY_WARNING},

	/* === Removed in somewm 2.0: awful.tag functional wrappers === */
	{"awful.tag.move(", "awful.tag.move() - removed in somewm 2.0",
	 "Set t.index = new_index instead", SEVERITY_CRITICAL},
	{"awful.tag.swap(", "awful.tag.swap() - removed in somewm 2.0",
	 "Call t:swap(other_tag) instead", SEVERITY_CRITICAL},
	{"awful.tag.delete(", "awful.tag.delete() - removed in somewm 2.0",
	 "Call t:delete() instead", SEVERITY_CRITICAL},
	{"awful.tag.gettags", "awful.tag.gettags() - removed in somewm 2.0",
	 "Read s.tags instead", SEVERITY_CRITICAL},
	{"awful.tag.setscreen", "awful.tag.setscreen() - removed in somewm 2.0",
	 "Set t.screen = s instead", SEVERITY_CRITICAL},
	{"awful.tag.getscreen", "awful.tag.getscreen() - removed in somewm 2.0",
	 "Read t.screen instead", SEVERITY_CRITICAL},
	{"awful.tag.selectedlist", "awful.tag.selectedlist() - removed in somewm 2.0",
	 "Read s.selected_tags instead", SEVERITY_CRITICAL},
	{"awful.tag.selected(", "awful.tag.selected() - removed in somewm 2.0",
	 "Read s.selected_tag instead", SEVERITY_CRITICAL},
	{"awful.tag.setmwfact", "awful.tag.setmwfact() - removed in somewm 2.0",
	 "Set t.master_width_factor = value instead", SEVERITY_CRITICAL},
	{"awful.tag.getmwfact", "awful.tag.getmwfact() - removed in somewm 2.0",
	 "Read t.master_width_factor instead", SEVERITY_CRITICAL},
	{"awful.tag.setlayout", "awful.tag.setlayout() - removed in somewm 2.0",
	 "Set t.layout = layout instead", SEVERITY_CRITICAL},
	{"awful.tag.setvolatile", "awful.tag.setvolatile() - removed in somewm 2.0",
	 "Set t.volatile = value instead", SEVERITY_CRITICAL},
	{"awful.tag.getvolatile", "awful.tag.getvolatile() - removed in somewm 2.0",
	 "Read t.volatile instead", SEVERITY_CRITICAL},
	{"awful.tag.setgap", "awful.tag.setgap() - removed in somewm 2.0",
	 "Set t.gap = value instead", SEVERITY_CRITICAL},
	{"awful.tag.getgap", "awful.tag.getgap() - removed in somewm 2.0",
	 "Read t.gap instead", SEVERITY_CRITICAL},
	{"awful.tag.setmfpol", "awful.tag.setmfpol() - removed in somewm 2.0",
	 "Set t.master_fill_policy = value instead", SEVERITY_CRITICAL},
	{"awful.tag.getmfpol", "awful.tag.getmfpol() - removed in somewm 2.0",
	 "Read t.master_fill_policy instead", SEVERITY_CRITICAL},
	{"awful.tag.setnmaster", "awful.tag.setnmaster() - removed in somewm 2.0",
	 "Set t.master_count = value instead", SEVERITY_CRITICAL},
	{"awful.tag.getnmaster", "awful.tag.getnmaster() - removed in somewm 2.0",
	 "Read t.master_count instead", SEVERITY_CRITICAL},
	{"awful.tag.seticon", "awful.tag.seticon() - removed in somewm 2.0",
	 "Set t.icon = value instead", SEVERITY_CRITICAL},
	{"awful.tag.geticon", "awful.tag.geticon() - removed in somewm 2.0",
	 "Read t.icon instead", SEVERITY_CRITICAL},
	{"awful.tag.setncol", "awful.tag.setncol() - removed in somewm 2.0",
	 "Set t.column_count = value instead", SEVERITY_CRITICAL},
	{"awful.tag.getncol", "awful.tag.getncol() - removed in somewm 2.0",
	 "Read t.column_count instead", SEVERITY_CRITICAL},
	{"awful.tag.getidx", "awful.tag.getidx() - removed in somewm 2.0",
	 "Read t.index instead", SEVERITY_CRITICAL},
	{"awful.tag.viewonly", "awful.tag.viewonly() - removed in somewm 2.0",
	 "Call t:view_only() instead", SEVERITY_CRITICAL},
	{"awful.tag.withcurrent", "awful.tag.withcurrent() - removed in somewm 2.0",
	 "Use awful.tag.viewmore(s.selected_tags) instead", SEVERITY_CRITICAL},

	/* === Removed in somewm 2.0: awful.client functional wrappers === */
	{"awful.client.jumpto", "awful.client.jumpto() - removed in somewm 2.0",
	 "Call c:jump_to(merge) instead", SEVERITY_CRITICAL},
	{"awful.client.getmaster", "awful.client.getmaster() - removed in somewm 2.0",
	 "Use awful.client.visible(s)[1] instead", SEVERITY_CRITICAL},
	{"awful.client.setmaster", "awful.client.setmaster() - removed in somewm 2.0",
	 "Call c:to_primary_section() instead", SEVERITY_CRITICAL},
	{"awful.client.setslave", "awful.client.setslave() - removed in somewm 2.0",
	 "Call c:to_secondary_section() instead", SEVERITY_CRITICAL},
	{"awful.client.moveresize", "awful.client.moveresize() - removed in somewm 2.0",
	 "Call c:relative_move(x, y, w, h) instead", SEVERITY_CRITICAL},
	{"awful.client.movetotag", "awful.client.movetotag() - removed in somewm 2.0",
	 "Call c:move_to_tag(target) instead", SEVERITY_CRITICAL},
	{"awful.client.toggletag", "awful.client.toggletag() - removed in somewm 2.0",
	 "Call c:toggle_tag(target) instead", SEVERITY_CRITICAL},
	{"awful.client.movetoscreen", "awful.client.movetoscreen() - removed in somewm 2.0",
	 "Call c:move_to_screen(s) instead", SEVERITY_CRITICAL},
	{"awful.client.mark(", "awful.client.mark() - removed in somewm 2.0",
	 "Set c.marked = true instead", SEVERITY_CRITICAL},
	{"awful.client.unmark(", "awful.client.unmark() - removed in somewm 2.0",
	 "Set c.marked = false instead", SEVERITY_CRITICAL},
	{"awful.client.ismarked", "awful.client.ismarked() - removed in somewm 2.0",
	 "Read c.marked instead", SEVERITY_CRITICAL},
	{"awful.client.togglemarked", "awful.client.togglemarked() - removed in somewm 2.0",
	 "Use c.marked = not c.marked instead", SEVERITY_CRITICAL},
	{"awful.client.getmarked", "awful.client.getmarked() - removed in somewm 2.0",
	 "Iterate client.get() and check c.marked instead", SEVERITY_CRITICAL},
	{"awful.client.floating.set", "awful.client.floating.set() - removed in somewm 2.0",
	 "Set c.floating = value instead", SEVERITY_CRITICAL},
	{"awful.client.floating.get", "awful.client.floating.get() - removed in somewm 2.0",
	 "Read c.floating instead", SEVERITY_CRITICAL},
	{"awful.client.floating.toggle", "awful.client.floating.toggle() - removed in somewm 2.0",
	 "Use c.floating = not c.floating instead", SEVERITY_CRITICAL},
	{"awful.client.isfixed", "awful.client.isfixed() - removed in somewm 2.0",
	 "Read c.is_fixed instead", SEVERITY_CRITICAL},
	{"awful.client.dockable.get", "awful.client.dockable.get() - removed in somewm 2.0",
	 "Read c.dockable instead", SEVERITY_CRITICAL},
	{"awful.client.dockable.set", "awful.client.dockable.set() - removed in somewm 2.0",
	 "Set c.dockable = value instead", SEVERITY_CRITICAL},
	{"awful.client.run_or_raise", "awful.client.run_or_raise() - removed in somewm 2.0",
	 "Use awful.spawn.single_instance or awful.spawn.raise_or_spawn instead",
	 SEVERITY_CRITICAL},
	{"awful.client.get_transient_for_matching", "awful.client.get_transient_for_matching() - removed in somewm 2.0",
	 "Call c:get_transient_for_matching(matcher) instead", SEVERITY_CRITICAL},
	{"awful.client.is_transient_for", "awful.client.is_transient_for() - removed in somewm 2.0",
	 "Call c:is_transient_for(c2) instead", SEVERITY_CRITICAL},

	/* === Removed in somewm 2.0: legacy _key, add_signal, and aliases === */
	{"_key.bind(", "_key module - removed in somewm 2.0",
	 "Use awful.key instead", SEVERITY_CRITICAL},
	{"_key.get_all(", "_key module - removed in somewm 2.0",
	 "Use awful.key instead", SEVERITY_CRITICAL},
	{"require(\"_key\")", "_key module - removed in somewm 2.0",
	 "Use awful.key instead", SEVERITY_CRITICAL},
	{"require('_key')", "_key module - removed in somewm 2.0",
	 "Use awful.key instead", SEVERITY_CRITICAL},
	{".add_signal(", "add_signal() - removed in somewm 2.0",
	 "Remove add_signal calls; connect handlers directly", SEVERITY_CRITICAL},
	{":add_signal(", "add_signal() - removed in somewm 2.0",
	 "Remove add_signal calls; connect handlers directly", SEVERITY_CRITICAL},
	{"awful.ipc.remove_subscriber", "awful.ipc.remove_subscriber - removed in somewm 2.0",
	 "Remove this call; the compositor owns subscriber connections",
	 SEVERITY_CRITICAL},
	{"gears.debug.deprecate_class", "gears.debug.deprecate_class - removed in somewm 2.0",
	 "Remove API-level proxy logic", SEVERITY_CRITICAL},
	{"awful.screen.getdistance_sq", "awful.screen.getdistance_sq - removed in somewm 2.0",
	 "Call s:get_square_distance(x, y) instead", SEVERITY_CRITICAL},
	{"awful.screen.padding", "awful.screen.padding - removed in somewm 2.0",
	 "Use the s.padding property instead", SEVERITY_CRITICAL},
	{"awful.mouse.client.dragtotag", "awful.mouse.client.dragtotag - removed in somewm 2.0",
	 "Set awful.mouse.snap.drag_to_tag_enabled and call awful.mouse.client.move(c)",
	 SEVERITY_CRITICAL},
	{"awful.mouse.client.corner", "awful.mouse.client.corner - removed in somewm 2.0",
	 "Use awful.placement.closest_corner instead", SEVERITY_CRITICAL},
	{"awful.mouse.client_under_pointer", "awful.mouse.client_under_pointer - removed in somewm 2.0",
	 "Read mouse.current_client instead", SEVERITY_CRITICAL},
	{"awful.key.execute", "awful.key.execute - removed in somewm 2.0",
	 "Use awful.keyboard.emulate_key_combination(modifiers, key) instead",
	 SEVERITY_CRITICAL},
	{"menubar.get(", "menubar.get() - removed in somewm 2.0",
	 "Use menubar.refresh(s) instead", SEVERITY_CRITICAL},
	{"recolor_titlebar_normal", "recolor_titlebar_normal - removed in somewm 2.0",
	 "Use beautiful.theme_assets.recolor_titlebar(t, c, \"normal\") instead",
	 SEVERITY_CRITICAL},
	{"recolor_titlebar_focus", "recolor_titlebar_focus - removed in somewm 2.0",
	 "Use beautiful.theme_assets.recolor_titlebar(t, c, \"focus\") instead",
	 SEVERITY_CRITICAL},
	{"gears.filesystem.mkdir", "gears.filesystem.mkdir - removed in somewm 2.0",
	 "Use gears.filesystem.make_directories(dir) instead", SEVERITY_CRITICAL},
	{"gears.filesystem.get_dir", "gears.filesystem.get_dir - removed in somewm 2.0",
	 "Use gears.filesystem.get_xdg_config_home() .. \"somewm/\" or get_cache_dir()",
	 SEVERITY_CRITICAL},
	{":ajust_ratio", "wibox.layout.ratio:ajust_ratio - removed in somewm 2.0",
	 "Use :adjust_ratio instead", SEVERITY_CRITICAL},
	{":ajust_widget_ratio", "wibox.layout.ratio:ajust_widget_ratio - removed in somewm 2.0",
	 "Use :adjust_widget_ratio instead", SEVERITY_CRITICAL},
	/* Opening paren avoids matching live :get_dimensions() methods. */
	{":get_dimension(", "wibox.layout.grid:get_dimension() - removed in somewm 2.0",
	 "Use the row_count and column_count properties instead",
	 SEVERITY_CRITICAL},

	/* === Removed in somewm 2.1: widget painters, hierarchy, drawing, classes === */
	/* Colon forms match method definitions/calls; prefixed field forms match
	 * field assignments without matching outfit, redraw, or on_draw. */
	{":fit(", "widget :fit() method - removed in somewm 2.1",
	 "Compose built-in widgets, register a Clay description, or draw to an image surface",
	 SEVERITY_WARNING},
	{".fit = function", "widget :fit() method - removed in somewm 2.1",
	 "Compose built-in widgets, register a Clay description, or draw to an image surface",
	 SEVERITY_WARNING},
	{" fit = function", "widget :fit() method - removed in somewm 2.1",
	 "Compose built-in widgets, register a Clay description, or draw to an image surface",
	 SEVERITY_WARNING},
	{"\tfit = function", "widget :fit() method - removed in somewm 2.1",
	 "Compose built-in widgets, register a Clay description, or draw to an image surface",
	 SEVERITY_WARNING},
	{".fit=function", "widget :fit() method - removed in somewm 2.1",
	 "Compose built-in widgets, register a Clay description, or draw to an image surface",
	 SEVERITY_WARNING},
	{" fit=function", "widget :fit() method - removed in somewm 2.1",
	 "Compose built-in widgets, register a Clay description, or draw to an image surface",
	 SEVERITY_WARNING},
	{"\tfit=function", "widget :fit() method - removed in somewm 2.1",
	 "Compose built-in widgets, register a Clay description, or draw to an image surface",
	 SEVERITY_WARNING},
	{":draw(", "widget :draw() method - removed in somewm 2.1",
	 "Compose built-in widgets, register a Clay description, or draw to an image surface",
	 SEVERITY_WARNING},
	{".draw = function", "widget :draw() method - removed in somewm 2.1",
	 "Compose built-in widgets, register a Clay description, or draw to an image surface",
	 SEVERITY_WARNING},
	{" draw = function", "widget :draw() method - removed in somewm 2.1",
	 "Compose built-in widgets, register a Clay description, or draw to an image surface",
	 SEVERITY_WARNING},
	{"\tdraw = function", "widget :draw() method - removed in somewm 2.1",
	 "Compose built-in widgets, register a Clay description, or draw to an image surface",
	 SEVERITY_WARNING},
	{".draw=function", "widget :draw() method - removed in somewm 2.1",
	 "Compose built-in widgets, register a Clay description, or draw to an image surface",
	 SEVERITY_WARNING},
	{" draw=function", "widget :draw() method - removed in somewm 2.1",
	 "Compose built-in widgets, register a Clay description, or draw to an image surface",
	 SEVERITY_WARNING},
	{"\tdraw=function", "widget :draw() method - removed in somewm 2.1",
	 "Compose built-in widgets, register a Clay description, or draw to an image surface",
	 SEVERITY_WARNING},
	{":layout(", "widget :layout() method - removed in somewm 2.1",
	 "Compose built-in widgets, register a Clay description, or draw to an image surface",
	 SEVERITY_WARNING},
	{"before_draw_children", "widget :before_draw_children() method - removed in somewm 2.1",
	 "Compose built-in widgets, register a Clay description, or draw to an image surface",
	 SEVERITY_WARNING},
	{"after_draw_children", "widget :after_draw_children() method - removed in somewm 2.1",
	 "Compose built-in widgets, register a Clay description, or draw to an image surface",
	 SEVERITY_WARNING},
	{"wibox.hierarchy", "wibox.hierarchy - removed in somewm 2.1",
	 "No replacement; inspect solved widget boxes with screen.inspector or somewm-client clay tree",
	 SEVERITY_CRITICAL},
	{"get_matrix_to_parent", "wibox.hierarchy:get_matrix_to_parent - removed in somewm 2.1",
	 "wibox.hierarchy was removed; inspect widget boxes with screen.inspector or somewm-client clay tree",
	 SEVERITY_CRITICAL},
	{"get_matrix_to_device", "wibox.hierarchy:get_matrix_to_device - removed in somewm 2.1",
	 "wibox.hierarchy was removed; inspect widget boxes with screen.inspector or somewm-client clay tree",
	 SEVERITY_CRITICAL},
	{"get_matrix_from_parent", "wibox.hierarchy:get_matrix_from_parent - removed in somewm 2.1",
	 "wibox.hierarchy was removed; inspect widget boxes with screen.inspector or somewm-client clay tree",
	 SEVERITY_CRITICAL},
	{"get_matrix_from_device", "wibox.hierarchy:get_matrix_from_device - removed in somewm 2.1",
	 "wibox.hierarchy was removed; inspect widget boxes with screen.inspector or somewm-client clay tree",
	 SEVERITY_CRITICAL},
	{"get_draw_extents", "wibox.hierarchy:get_draw_extents - removed in somewm 2.1",
	 "wibox.hierarchy was removed; inspect widget boxes with screen.inspector or somewm-client clay tree",
	 SEVERITY_CRITICAL},
	{".fit_widget(", "wibox.widget.base.fit_widget - removed in somewm 2.1",
	 "Use wibox layouts and containers; Clay computes widget geometry",
	 SEVERITY_CRITICAL},
	{".layout_widget(", "wibox.widget.base.layout_widget - removed in somewm 2.1",
	 "Use wibox layouts and containers; Clay computes widget geometry",
	 SEVERITY_CRITICAL},
	{".place_widget_at(", "wibox.widget.base.place_widget_at - removed in somewm 2.1",
	 "Use wibox layouts and containers; Clay computes widget geometry",
	 SEVERITY_CRITICAL},
	{".place_widget_via_matrix(", "wibox.widget.base.place_widget_via_matrix - removed in somewm 2.1",
	 "Use wibox layouts and containers; Clay computes widget geometry",
	 SEVERITY_CRITICAL},
	{".rect_to_device_geometry(", "wibox.widget.base.rect_to_device_geometry - removed in somewm 2.1",
	 "Use wibox layouts and containers; Clay computes widget geometry",
	 SEVERITY_CRITICAL},
	{"no_parent_I_know_what_I_am_doing", "wibox.widget.base.no_parent_I_know_what_I_am_doing - removed in somewm 2.1",
	 "Remove it; base.fit_widget and base.layout_widget were removed",
	 SEVERITY_WARNING},
	{"draw_to_cairo_context", "wibox.widget.draw_to_cairo_context - removed in somewm 2.1",
	 "Use root.content(), screen.content, or somewm-client screenshot instead",
	 SEVERITY_CRITICAL},
	{"draw_to_image_surface", "wibox.widget.draw_to_image_surface - removed in somewm 2.1",
	 "Use root.content(), screen.content, or somewm-client screenshot instead",
	 SEVERITY_CRITICAL},
	{"draw_to_svg_file", "wibox.widget.draw_to_svg_file - removed in somewm 2.1",
	 "Use root.content(), screen.content, or somewm-client screenshot instead",
	 SEVERITY_CRITICAL},
	{":to_widget(", "wibox:to_widget() - removed in somewm 2.1",
	 "Use root.content(), screen.content, or somewm-client screenshot instead",
	 SEVERITY_CRITICAL},
	{":save_to_svg(", "wibox:save_to_svg() - removed in somewm 2.1",
	 "Use root.content(), screen.content, or somewm-client screenshot instead",
	 SEVERITY_CRITICAL},
	{"wibox.container.border", "wibox.container.border - removed in somewm 2.1",
	 "Use wibox.container.background with border_width, border_color, and shape",
	 SEVERITY_CRITICAL},
	{"awesome.systray", "awesome.systray - removed in somewm 2.1",
	 "Use wibox.widget.systray instead", SEVERITY_CRITICAL},
	{"get_height_for_width", "textbox:get_height_for_width() - removed in somewm 2.1",
	 "Clay wraps and sizes text automatically; give the popup a maximum_width",
	 SEVERITY_CRITICAL},
	{"awful.client.shape", "awful.client.shape - removed in somewm 2.1",
	 "Use client.shape instead", SEVERITY_CRITICAL},
	{"completed_with_payload_callback", "ruled.client.completed_with_payload_callback - removed in somewm 2.1",
	 "Use ruled.client.execute instead", SEVERITY_CRITICAL},
	{"awesome.start_animation", "awesome.start_animation - removed in somewm 2.1",
	 "Use object .animation policies or widget:animate{} instead",
	 SEVERITY_CRITICAL},

	/* === Removed in somewm 2.1: specific retired properties and theme vars === */
	{"minimum_column_width", "grid.minimum_column_width - removed in somewm 2.1",
	 "Remove it; setting minimum_column_width on wibox.layout.grid is ignored",
	 SEVERITY_WARNING},
	{"inner_fill_strategy", "ratio.inner_fill_strategy - removed in somewm 2.1",
	 "Remove it; setting inner_fill_strategy on wibox.layout.ratio is ignored",
	 SEVERITY_WARNING},
	{"stretch_horizontally", "background.stretch_horizontally - removed in somewm 2.1",
	 "Remove it; children fill wibox.container.background automatically",
	 SEVERITY_WARNING},
	{"stretch_vertically", "background.stretch_vertically - removed in somewm 2.1",
	 "Remove it; children fill wibox.container.background automatically",
	 SEVERITY_WARNING},
	{"horizontal_crop", "tile.horizontal_crop - removed in somewm 2.1",
	 "Remove it; setting horizontal_crop on wibox.container.tile is ignored",
	 SEVERITY_WARNING},
	{"vertical_crop", "tile.vertical_crop - removed in somewm 2.1",
	 "Remove it; setting vertical_crop on wibox.container.tile is ignored",
	 SEVERITY_WARNING},
	{"ticks_gap", "progressbar.ticks_gap - removed in somewm 2.1",
	 "Remove it; setting ticks_gap on wibox.widget.progressbar is ignored",
	 SEVERITY_WARNING},
	/* Prefix forms avoid matching slider_handle_margins on the same line. */
	{".handle_margins", "slider.handle_margins - removed in somewm 2.1",
	 "Remove it; setting handle_margins on wibox.widget.slider is ignored",
	 SEVERITY_WARNING},
	{" handle_margins", "slider.handle_margins - removed in somewm 2.1",
	 "Remove it; setting handle_margins on wibox.widget.slider is ignored",
	 SEVERITY_WARNING},
	{"\thandle_margins", "slider.handle_margins - removed in somewm 2.1",
	 "Remove it; setting handle_margins on wibox.widget.slider is ignored",
	 SEVERITY_WARNING},
	{"empty_cell_mode", "calendar.empty_cell_mode - removed in somewm 2.1",
	 "Remove it; setting empty_cell_mode on wibox.widget.calendar is ignored",
	 SEVERITY_WARNING},
	/* Prefix forms avoid matching checkbox_check_* theme variables on the same line. */
	{".check_border_color", "checkbox.check_border_color - removed in somewm 2.1",
	 "Remove it; wibox.widget.checkbox draws its check with shape",
	 SEVERITY_WARNING},
	{" check_border_color", "checkbox.check_border_color - removed in somewm 2.1",
	 "Remove it; wibox.widget.checkbox draws its check with shape",
	 SEVERITY_WARNING},
	{"\tcheck_border_color", "checkbox.check_border_color - removed in somewm 2.1",
	 "Remove it; wibox.widget.checkbox draws its check with shape",
	 SEVERITY_WARNING},
	{".check_border_width", "checkbox.check_border_width - removed in somewm 2.1",
	 "Remove it; wibox.widget.checkbox draws its check with shape",
	 SEVERITY_WARNING},
	{" check_border_width", "checkbox.check_border_width - removed in somewm 2.1",
	 "Remove it; wibox.widget.checkbox draws its check with shape",
	 SEVERITY_WARNING},
	{"\tcheck_border_width", "checkbox.check_border_width - removed in somewm 2.1",
	 "Remove it; wibox.widget.checkbox draws its check with shape",
	 SEVERITY_WARNING},
	{".check_shape", "checkbox.check_shape - removed in somewm 2.1",
	 "Use shape on wibox.widget.checkbox instead", SEVERITY_WARNING},
	{" check_shape", "checkbox.check_shape - removed in somewm 2.1",
	 "Use shape on wibox.widget.checkbox instead", SEVERITY_WARNING},
	{"\tcheck_shape", "checkbox.check_shape - removed in somewm 2.1",
	 "Use shape on wibox.widget.checkbox instead", SEVERITY_WARNING},
	{"radialprogressbar_paddings", "beautiful.radialprogressbar_paddings - removed in somewm 2.1",
	 "Remove this theme variable; radialprogressbar paddings was removed",
	 SEVERITY_WARNING},
	{"slider_bar_border_color", "beautiful.slider_bar_border_color - removed in somewm 2.1",
	 "Remove this theme variable; slider bar_border_color was removed",
	 SEVERITY_WARNING},
	{"slider_bar_border_width", "beautiful.slider_bar_border_width - removed in somewm 2.1",
	 "Remove this theme variable; slider bar_border_width was removed",
	 SEVERITY_WARNING},
	{"slider_handle_margins", "beautiful.slider_handle_margins - removed in somewm 2.1",
	 "Remove this theme variable; slider handle_margins was removed",
	 SEVERITY_WARNING},
	{"calendar_empty_color", "beautiful.calendar_empty_color - removed in somewm 2.1",
	 "Remove this theme variable; calendar empty_color was removed",
	 SEVERITY_WARNING},
	{"checkbox_check_border_color", "beautiful.checkbox_check_border_color - removed in somewm 2.1",
	 "Remove this theme variable; checkbox check_border_color was removed",
	 SEVERITY_WARNING},
	{"checkbox_check_border_width", "beautiful.checkbox_check_border_width - removed in somewm 2.1",
	 "Remove this theme variable; checkbox check_border_width was removed",
	 SEVERITY_WARNING},
	{"checkbox_check_shape", "beautiful.checkbox_check_shape - removed in somewm 2.1",
	 "Remove this theme variable; use checkbox shape instead",
	 SEVERITY_WARNING},
	{"uncovered_areas_color", "awful.wallpaper.uncovered_areas_color - removed in somewm 2.1",
	 "Remove it; the root wallpaper shows in uncovered areas",
	 SEVERITY_WARNING},
	{".scroll_duration", "carousel.scroll_duration - removed in somewm 2.1",
	 "Use beautiful.animation_layout_duration or somewm.animation.layout_duration instead",
	 SEVERITY_WARNING},
	{"layout_animation.easing", "somewm.layout_animation.easing - removed in somewm 2.1",
	 "Remove it; use somewm.animation built-in easing curves instead",
	 SEVERITY_WARNING},
	/* Trailing delimiter avoids matching live shape_border_width and shape_border_color. */
	{".shape_border ", "drawin.shape_border - removed in somewm 2.1",
	 "Remove it; the renderer draws shaped wibox borders from border_width and border_color",
	 SEVERITY_WARNING},
	{".shape_border=", "drawin.shape_border - removed in somewm 2.1",
	 "Remove it; the renderer draws shaped wibox borders from border_width and border_color",
	 SEVERITY_WARNING},
	{".shape_border\n", "drawin.shape_border - removed in somewm 2.1",
	 "Remove it; the renderer draws shaped wibox borders from border_width and border_color",
	 SEVERITY_WARNING},
	{" shape_border =", "drawin.shape_border - removed in somewm 2.1",
	 "Remove it; the renderer draws shaped wibox borders from border_width and border_color",
	 SEVERITY_WARNING},
	{"\tshape_border =", "drawin.shape_border - removed in somewm 2.1",
	 "Remove it; the renderer draws shaped wibox borders from border_width and border_color",
	 SEVERITY_WARNING},

	/* === Changed in somewm 2.0.1 and 2.1 === */
	/* Prefix forms avoid matching gears.surface.apply_shape_bounding and client_shape_*. */
	{".shape_bounding", "shape_bounding - ignored in somewm 2.1",
	 "Use client.shape or wibox.shape instead; mask properties are ignored",
	 SEVERITY_WARNING},
	{" shape_bounding =", "shape_bounding - ignored in somewm 2.1",
	 "Use client.shape or wibox.shape instead; mask properties are ignored",
	 SEVERITY_WARNING},
	{"\tshape_bounding =", "shape_bounding - ignored in somewm 2.1",
	 "Use client.shape or wibox.shape instead; mask properties are ignored",
	 SEVERITY_WARNING},
	{".shape_clip", "shape_clip - ignored in somewm 2.1",
	 "Use client.shape or wibox.shape instead (or wibox.layout.stack for unclipped children)",
	 SEVERITY_WARNING},
	{" shape_clip =", "shape_clip - ignored in somewm 2.1",
	 "Use client.shape or wibox.shape instead (or wibox.layout.stack for unclipped children)",
	 SEVERITY_WARNING},
	{"\tshape_clip =", "shape_clip - ignored in somewm 2.1",
	 "Use client.shape or wibox.shape instead (or wibox.layout.stack for unclipped children)",
	 SEVERITY_WARNING},
	{".shape_input", "shape_input - ignored in somewm 2.1",
	 "Use client.shape or wibox.shape instead; mask properties are ignored",
	 SEVERITY_WARNING},
	{" shape_input =", "shape_input - ignored in somewm 2.1",
	 "Use client.shape or wibox.shape instead; mask properties are ignored",
	 SEVERITY_WARNING},
	{"\tshape_input =", "shape_input - ignored in somewm 2.1",
	 "Use client.shape or wibox.shape instead; mask properties are ignored",
	 SEVERITY_WARNING},
	{"client_shape_bounding", "client_shape_bounding - always nil in somewm 2.1",
	 "Always reads nil; use client.shape instead", SEVERITY_WARNING},
	{"client_shape_clip", "client_shape_clip - always nil in somewm 2.1",
	 "Always reads nil; use client.shape instead", SEVERITY_WARNING},
	{"client_shape_input", "client_shape_input - removed in 1.4.3 and always nil",
	 "Always reads nil; use client.shape instead", SEVERITY_WARNING},
	{"clip_directional", "shadow clip_directional - ignored since somewm 2.0.1",
	 "Remove it; shadows fade on every side without directional clipping",
	 SEVERITY_WARNING},
	{"shadow_clip", "beautiful.shadow_clip - ignored since somewm 2.0.1",
	 "Remove it; shadows fade on every side without directional clipping",
	 SEVERITY_WARNING},
	{"bgimage = function", "bgimage function - not drawn in somewm 2.1",
	 "Pass an image path or cairo surface instead; bgimage functions are not drawn",
	 SEVERITY_WARNING},
	{"bgimage=function", "bgimage function - not drawn in somewm 2.1",
	 "Pass an image path or cairo surface instead; bgimage functions are not drawn",
	 SEVERITY_WARNING},
	{":set_bgimage(function", "bgimage function - not drawn in somewm 2.1",
	 "Pass an image path or cairo surface instead; bgimage functions are not drawn",
	 SEVERITY_WARNING},
	{"wrap = \"char\"", "textbox wrap = \"char\" - wraps at words in somewm 2.1",
	 "Textboxes wrap at words in every mode; character wrapping is not applied",
	 SEVERITY_INFO},
	{"wrap = 'char'", "textbox wrap = \"char\" - wraps at words in somewm 2.1",
	 "Textboxes wrap at words in every mode; character wrapping is not applied",
	 SEVERITY_INFO},
	{"wrap=\"char\"", "textbox wrap = \"char\" - wraps at words in somewm 2.1",
	 "Textboxes wrap at words in every mode; character wrapping is not applied",
	 SEVERITY_INFO},
	{"wrap='char'", "textbox wrap = \"char\" - wraps at words in somewm 2.1",
	 "Textboxes wrap at words in every mode; character wrapping is not applied",
	 SEVERITY_INFO},
	{":set_wrap(\"char\")", "textbox wrap = \"char\" - wraps at words in somewm 2.1",
	 "Textboxes wrap at words in every mode; character wrapping is not applied",
	 SEVERITY_INFO},
	{":set_wrap('char')", "textbox wrap = \"char\" - wraps at words in somewm 2.1",
	 "Textboxes wrap at words in every mode; character wrapping is not applied",
	 SEVERITY_INFO},
	{"wibox.container.tile", "wibox.container.tile - draws one copy in somewm 2.1",
	 "Draws one copy placed like wibox.container.place instead of repeating; use wibox.container.place or set tiled = false",
	 SEVERITY_INFO},
	{"wibox.container.rotate", "wibox.container.rotate - behavior changed in somewm 2.1",
	 "Text draws as one line; multiline text, scroll containers, and nested rotate/mirror are omitted, and clicks use rotated coordinates",
	 SEVERITY_INFO},
	{"wibox.container.mirror", "wibox.container.mirror - behavior changed in somewm 2.1",
	 "Text draws as one line; multiline text, scroll containers, and nested rotate/mirror are omitted",
	 SEVERITY_INFO},
	{"somewm.layout_animation", "somewm.layout_animation - deprecated in somewm 2.1",
	 "Set somewm.animation.layout_duration or beautiful.animation_layout_duration instead",
	 SEVERITY_INFO},

	{NULL, NULL, NULL, 0}
};

/** Check if a line contains "somewm:ignore" suppression marker.
 * Allows users to suppress pattern detection on specific lines, e.g.:
 *   local cmd = "flameshot gui" -- somewm:ignore guarded by runtime check
 */
static bool
line_has_suppression(const char *line_start, int line_len)
{
	if (line_len < 13)  /* strlen("somewm:ignore") */
		return false;
	int len = line_len < 200 ? line_len : 200;
	char buf[201];
	memcpy(buf, line_start, len);
	buf[len] = '\0';
	return strstr(buf, "somewm:ignore") != NULL;
}

typedef void (*pattern_match_cb_t)(const char *config_path, int line_num,
                                   const char *line_start, int line_len,
                                   const x11_pattern_t *pattern);

/** Scan file content against a NULL-terminated pattern table, skipping
 * commented lines and lines marked with somewm:ignore. */
static void
scan_pattern_table(const char *config_path, const char *content,
                   const x11_pattern_t *patterns, pattern_match_cb_t on_match)
{
	const x11_pattern_t *pattern;

	for (pattern = patterns; pattern->pattern != NULL; pattern++) {
		const char *match_pos, *search = content;

		/* Every occurrence, not just the first: a mention in a comment
		 * would otherwise mask the real use further down the file. */
		while ((match_pos = strstr(search, pattern->pattern)) != NULL) {
			int line_num = 1;
			const char *line_start;
			const char *newline;
			int line_len;

			search = match_pos + 1;

			for (line_start = content; line_start < match_pos; line_start++) {
				if (*line_start == '\n')
					line_num++;
			}

			line_start = match_pos;
			while (line_start > content && *(line_start - 1) != '\n')
				line_start--;
			newline = strchr(line_start, '\n');
			line_len = newline ? (int)(newline - line_start) : (int)strlen(line_start);
			if (line_len > 200)
				line_len = 200;

			/* Skip commented lines */
			{
				const char *p = line_start;
				while (p < match_pos && (*p == ' ' || *p == '\t'))
					p++;
				if (p[0] == '-' && p[1] == '-')
					continue;
			}

			/* Skip lines with somewm:ignore suppression */
			if (line_has_suppression(line_start, line_len))
				continue;

			on_match(config_path, line_num, line_start, line_len, pattern);
		}
	}
}

/* Bounds recursion depth only. The visited list ends cycles. */
#define PRESCAN_MAX_DEPTH 64

/* Every file scanned in the current walk */
static char **prescan_visited = NULL;
static size_t prescan_visited_count = 0;
static size_t prescan_visited_cap = 0;

/** Record a file as scanned in this walk.
 * \param path File about to be scanned
 * \return false if the walk already scanned it, or it cannot be recorded
 */
static bool
prescan_visit(const char *path)
{
	char *copy;
	size_t i;

	for (i = 0; i < prescan_visited_count; i++)
		if (!strcmp(prescan_visited[i], path))
			return false;

	if (prescan_visited_count == prescan_visited_cap) {
		size_t cap = prescan_visited_cap ? prescan_visited_cap * 2 : 64;
		char **grown = realloc(prescan_visited, cap * sizeof(*grown));

		if (!grown)
			return false;
		prescan_visited = grown;
		prescan_visited_cap = cap;
	}

	copy = strdup(path);
	if (!copy)
		return false;
	prescan_visited[prescan_visited_count++] = copy;
	return true;
}

/** Forget every file the walk recorded */
static void
prescan_cleanup_visited(void)
{
	size_t i;

	for (i = 0; i < prescan_visited_count; i++)
		free(prescan_visited[i]);
	free(prescan_visited);
	prescan_visited = NULL;
	prescan_visited_count = prescan_visited_cap = 0;
}

/** Internal recursive pre-scan function */
static void
luaA_prescan_file(const char *config_path, const char *module,
                  const char *config_dir, int depth);

static const char *
prescan_skip_blanks(const char *p)
{
	while (*p == ' ' || *p == '\t')
		p++;
	return p;
}

/** Match `...` or `(...)` followed by `..`, the prefix of
 * require(... .. "name").
 * \param p Position of the first argument
 * \return Position of the literal's opening quote, or NULL for any other form
 */
static const char *
prescan_skip_vararg_concat(const char *p)
{
	bool wrapped = *p == '(';

	if (wrapped)
		p = prescan_skip_blanks(p + 1);
	if (strncmp(p, "...", 3) != 0)
		return NULL;
	p += 3;
	if (wrapped) {
		p = prescan_skip_blanks(p);
		if (*p != ')')
			return NULL;
		p++;
	}
	p = prescan_skip_blanks(p);
	if (strncmp(p, "..", 2) != 0 || p[2] == '.')
		return NULL;
	p = prescan_skip_blanks(p + 2);
	return (*p == '"' || *p == '\'') ? p : NULL;
}

/** Read the next require("mod") out of a file, skipping qualified calls such
 * as lgi.require() and requires that are commented out.
 *
 * require(... .. "lit") and require((...) .. "lit") name module..lit, where
 * module is the name this file was required as. The config file has none, so
 * there the call is skipped.
 * \param pos Cursor into content, advanced past the match
 * \param content Start of the file, for backwards line scanning
 * \param module Name this file was required as, or NULL
 * \param out Receives the module name
 * \param outlen Size of out
 * \return true when a module name was read
 */
static bool
prescan_next_require(const char **pos, const char *content, const char *module,
                     char *out, size_t outlen, int *line_out)
{
	const char *p = *pos;

	while ((p = strstr(p, "require")) != NULL) {
		const char *start, *end, *line, *indent, *args, *prefix = "";
		bool relative;
		char quote;
		size_t len;

		/* lgi.require(), foo.require() - not a module load */
		if (p > content && *(p - 1) == '.') {
			p += 7;
			continue;
		}

		line = p;
		while (line > content && *(line - 1) != '\n')
			line--;
		if (line_out) {
			const char *c;
			*line_out = 1;
			for (c = content; c < line; c++)
				if (*c == '\n')
					(*line_out)++;
		}
		for (indent = line; indent < p && (*indent == ' ' || *indent == '\t'); indent++)
			;
		if (indent[0] == '-' && indent[1] == '-') {
			p += 7;
			continue;
		}

		p += 7;
		args = p;
		while (*p == ' ' || *p == '\t' || *p == '(')
			p++;
		relative = false;
		if (*p != '"' && *p != '\'') {
			p = prescan_skip_blanks(args);
			p = *p == '(' ?
				prescan_skip_vararg_concat(prescan_skip_blanks(p + 1)) : NULL;
			if (!p || !module) {
				p = args;
				continue;
			}
			prefix = module;
			relative = true;
		}

		quote = *p++;
		start = p;
		end = strchr(p, quote);
		if (!end)
			continue;

		/* require(... .. "." .. name) is not module..lit */
		if (relative && *prescan_skip_blanks(end + 1) != ')') {
			p = end + 1;
			continue;
		}

		len = strlen(prefix);
		if (len + (size_t)(end - start) >= outlen - 1) {
			p = end + 1;
			continue;
		}
		memcpy(out, prefix, len);
		memcpy(out + len, start, end - start);
		len += end - start;
		out[len] = '\0';

		/* require("pkg.mod." .. name) leaves a trailing dot, which becomes a
		 * trailing slash and resolves to the same file twice. A concatenated
		 * name cannot be resolved statically, so skip it. */
		if (len == 0 || out[0] == '.' || out[len - 1] == '.' ||
		    strstr(out, "..") != NULL) {
			p = end + 1;
			continue;
		}

		*pos = end + 1;
		return true;
	}

	*pos = content + strlen(content);
	return false;
}

/** Reduce a config path to the directory holding it, in place.
 *
 * A bare filename gives ".", so `somewm --check rc.lua` walks the requires
 * instead of quietly scanning one file.
 * \param path Config path, overwritten with its directory
 * \return path, now the directory
 */
static const char *
prescan_dirname(char *path)
{
	char *last_slash = strrchr(path, '/');

	if (last_slash)
		*last_slash = '\0';
	else
		strcpy(path, ".");

	return path;
}

/* A Lua state carrying somewm's real search paths, so the scanners ask Lua
 * where a module lives instead of guessing. The boot pre-scan and --check both
 * resolve through it, so they walk the same set of files. */
static lua_State *prescan_resolver_L = NULL;

#define PRESCAN_RESOLVER_KEY "somewm.prescan.resolve"

/* Resolve a module the way require() does, but without loading it: neither
 * scanner may run the config. package.searchpath arrived in 5.2, so 5.1 gets
 * the same walk over the ';'-separated templates. Answers are kept, because a
 * config split across files requires the same handful of modules in each one
 * and a miss costs an open() per template. */
static const char prescan_resolver_lua[] =
	"local searchpath = package.searchpath or function(name, path)\n"
	"  local fname = (name:gsub('%.', '/'))\n"
	"  for tmpl in path:gmatch('[^;]+') do\n"
	"    local candidate = (tmpl:gsub('%?', fname))\n"
	"    local f = io.open(candidate, 'r')\n"
	"    if f then f:close() return candidate end\n"
	"  end\n"
	"end\n"
	"local seen = {}\n"
	"return function(name)\n"
	"  local hit = seen[name]\n"
	"  if hit ~= nil then return hit or nil end\n"
	"  if package.loaded[name] ~= nil or package.preload[name] ~= nil then\n"
	"    seen[name] = ''\n"
	"    return ''\n"
	"  end\n"
	"  local found = searchpath(name, package.path)\n"
	"           or searchpath(name, package.cpath)\n"
	"  seen[name] = found or false\n"
	"  return found\n"
	"end\n";

/** Build the state the scanners resolve requires against.
 * \param config_dir Directory holding the config, or NULL
 */
static void
prescan_resolver_init(const char *config_dir)
{
	lua_State *L = luaL_newstate();

	if (!L)
		return;

	luaL_openlibs(L);
	luaA_setup_package_paths(L);

	/* The config directory goes on front, exactly as it does at load time. */
	if (config_dir)
		luaA_prepend_module_dir(L, config_dir);

	if (luaL_loadstring(L, prescan_resolver_lua) || lua_pcall(L, 0, 1, 0)) {
		lua_close(L);
		return;
	}
	lua_setfield(L, LUA_REGISTRYINDEX, PRESCAN_RESOLVER_KEY);

	prescan_resolver_L = L;
}

static void
prescan_resolver_free(void)
{
	if (prescan_resolver_L) {
		lua_close(prescan_resolver_L);
		prescan_resolver_L = NULL;
	}
}

/** Ask Lua whether require() would find a module.
 * \param name Module name as written in require()
 * \param path Receives the file it resolves to, empty for a built-in
 * \param pathlen Size of path
 * \return true if require() would find it
 */
static bool
prescan_resolve_module(const char *name, char *path, size_t pathlen)
{
	lua_State *L = prescan_resolver_L;
	const char *found;
	bool ok = false;

	path[0] = '\0';

	/* With no resolver there is nothing to test, so stay quiet rather than
	 * call every module missing. */
	if (!L)
		return true;

	lua_getfield(L, LUA_REGISTRYINDEX, PRESCAN_RESOLVER_KEY);
	lua_pushstring(L, name);
	if (lua_pcall(L, 1, 1, 0)) {
		lua_pop(L, 1);
		return true;
	}

	found = lua_tostring(L, -1);
	if (found) {
		snprintf(path, pathlen, "%s", found);
		ok = true;
	}
	lua_pop(L, 1);

	return ok;
}

/** Did a module resolve through one of the config-local Lua templates?
 *
 * A directory prefix alone also includes bundled libraries when the config
 * lives above lua/, as the development default does. Match the actual module
 * templates so user overrides are scanned but library search paths are not.
 * \param config_dir Directory holding the config
 * \param name Required module name
 * \param resolved File the module resolved to
 */
static bool
prescan_module_is_config_local(const char *config_dir, const char *name,
                              const char *resolved)
{
	char module[PATH_MAX], candidate[PATH_MAX];
	int len;

	if (!config_dir || !resolved[0] || strlen(name) >= sizeof(module))
		return false;

	strcpy(module, name);
	for (char *p = module; *p; p++)
		if (*p == '.')
			*p = '/';

	len = snprintf(candidate, sizeof(candidate), "%s/%s.lua", config_dir, module);
	if (len >= 0 && (size_t)len < sizeof(candidate) && !strcmp(resolved, candidate))
		return true;
	len = snprintf(candidate, sizeof(candidate), "%s/%s/init.lua", config_dir, module);
	return len >= 0 && (size_t)len < sizeof(candidate) && !strcmp(resolved, candidate);
}

/** Scan every require()d file for X11 patterns.
 * \param content File content to scan
 * \param module Name the file was required as, NULL for the config file
 * \param config_dir Directory for resolving relative requires
 * \param depth Current recursion depth
 */
static void
luaA_prescan_requires(const char *content, const char *module,
                      const char *config_dir, int depth)
{
	const char *pos = content;
	char module_name[256];
	char resolved[PATH_MAX];
	int require_line = 0;

	if (depth >= PRESCAN_MAX_DEPTH)
		return;

	while (prescan_next_require(&pos, content, module, module_name,
	                            sizeof(module_name), &require_line)) {
		/* Only descend into the user's own files. Library and rock sources
		 * are not theirs to fix, and a C module is not Lua at all. */
		if (prescan_resolve_module(module_name, resolved, sizeof(resolved))
		    && prescan_module_is_config_local(config_dir, module_name, resolved))
			luaA_prescan_file(resolved, module_name, config_dir, depth + 1);
	}
}

static void
prescan_report_match(const char *config_path, int line_num,
                     const char *line_start, int line_len,
                     const x11_pattern_t *pattern)
{
	fprintf(stderr, "\n");
	fprintf(stderr, "somewm: *** X11 PATTERN DETECTED ***\n");
	fprintf(stderr, "somewm: File: %s:%d\n", config_path, line_num);
	fprintf(stderr, "somewm: Pattern: %s\n", pattern->description);
	fprintf(stderr, "somewm: \n");
	fprintf(stderr, "somewm: This may hang on Wayland (no X11 display).\n");
	fprintf(stderr, "somewm: Suggestion: %s\n", pattern->suggestion);
	{
		const char *doc = pattern_doc_url(pattern->description);
		if (doc)
			fprintf(stderr, "somewm: Docs: %s\n", doc);
	}
	fprintf(stderr, "somewm: \n");

	/* Show the offending line */
	if (line_len > 0) {
		fprintf(stderr, "somewm: Line %d: %.*s\n", line_num,
		        line_len, line_start);
	}

	/* Store first detected pattern for Lua notification */
	if (!globalconf.load.x11_fallback.config_path) {
		globalconf.load.x11_fallback.config_path = strdup(config_path);
		globalconf.load.x11_fallback.line_number = line_num;
		globalconf.load.x11_fallback.pattern_desc = strdup(pattern->description);
		globalconf.load.x11_fallback.suggestion = strdup(pattern->suggestion);
		globalconf.load.x11_fallback.line_content = strndup(line_start, line_len);
	}
}

/** Internal pre-scan implementation with recursion
 * \param config_path Path to the config file
 * \param module Name the file was required as, NULL for the config file
 * \param config_dir Directory containing the config (for require resolution)
 * \param depth Current recursion depth
 */
static void
luaA_prescan_file(const char *config_path, const char *module,
                  const char *config_dir, int depth)
{
	FILE *fp;
	char *content = NULL;
	long file_size;

	/* Check recursion depth */
	if (depth >= PRESCAN_MAX_DEPTH)
		return;

	if (!prescan_visit(config_path))
		return;

	fp = fopen(config_path, "r");
	if (!fp) {
		/* File doesn't exist - not a pre-scan failure, let normal loading handle it */
		return;
	}

	/* Get file size */
	fseek(fp, 0, SEEK_END);
	file_size = ftell(fp);
	fseek(fp, 0, SEEK_SET);

	if (file_size <= 0 || file_size > 10 * 1024 * 1024) {
		/* Empty or too large (>10MB) - skip pre-scan */
		fclose(fp);
		return;
	}

	content = malloc(file_size + 1);
	if (!content) {
		fclose(fp);
		return;
	}

	if (fread(content, 1, file_size, fp) != (size_t)file_size) {
		free(content);
		fclose(fp);
		return;
	}
	content[file_size] = '\0';
	fclose(fp);

	/* Scan only x11_patterns at startup; removed APIs stay in check mode. */
	scan_pattern_table(config_path, content, x11_patterns, prescan_report_match);

	/* Recursively scan required files */
	luaA_prescan_requires(content, module, config_dir, depth);

	free(content);
}

/** Public pre-scan function - scans config and all required files
 * \param config_path Path to the main config file
 * \param config_dir Directory containing the config (for require resolution)
 */
static void
luaA_prescan_config(const char *config_path, const char *config_dir)
{
	char dir_buf[PATH_MAX];
	const char *dir = config_dir;

	/* Reset visited tracking */
	prescan_cleanup_visited();

	if (!config_path || access(config_path, R_OK) != 0)
		return;

	/* If no config_dir provided, derive from config_path */
	if (!dir) {
		strncpy(dir_buf, config_path, sizeof(dir_buf) - 1);
		dir_buf[sizeof(dir_buf) - 1] = '\0';
		dir = prescan_dirname(dir_buf);
	}

	prescan_resolver_init(dir);
	luaA_prescan_file(config_path, NULL, dir, 0);
	prescan_resolver_free();

	prescan_cleanup_visited();
}

/* ============================================================================
 * Check Mode: `somewm --check <config>` for config compatibility analysis
 * ============================================================================
 * Scans config without starting compositor and outputs a report.
 */

/* Maximum issues to track in check mode */
#define CHECK_MAX_ISSUES 200

/* Stored issue for check mode report */
typedef struct {
	char *file_path;
	int line_number;
	char *line_content;
	const char *pattern_desc;   /* Points into x11_patterns - don't free */
	const char *suggestion;     /* Points into x11_patterns - don't free */
	const char *doc;            /* Points into x11_patterns - don't free */
	x11_severity_t severity;
	bool is_syntax_error;       /* If true, pattern_desc is dynamically allocated */
} check_issue_t;

/* Global state for check mode */
static check_issue_t check_issues[CHECK_MAX_ISSUES];
static int check_issue_count = 0;
static int check_counts[3] = {0, 0, 0};  /* info, warning, critical */

/** Reset check mode state */
static void
check_mode_reset(void)
{
	int i;
	for (i = 0; i < check_issue_count; i++) {
		free(check_issues[i].file_path);
		free(check_issues[i].line_content);
		if (check_issues[i].is_syntax_error)
			free((void *)check_issues[i].pattern_desc);
	}
	check_issue_count = 0;
	check_counts[0] = check_counts[1] = check_counts[2] = 0;
}

/** Store an issue found during check mode scan */
static void
check_mode_add_issue(const char *file_path, int line_num, const char *line_content,
                     const x11_pattern_t *pattern)
{
	check_issue_t *issue;
	int i;

	if (check_issue_count >= CHECK_MAX_ISSUES)
		return;

	/* Several patterns describe the same tool ("xclip, 'xclip, | xclip), so one
	 * line can match more than once. Report it once. */
	for (i = 0; i < check_issue_count; i++) {
		if (check_issues[i].line_number == line_num &&
		    !check_issues[i].is_syntax_error &&
		    !strcmp(check_issues[i].pattern_desc, pattern->description) &&
		    !strcmp(check_issues[i].file_path, file_path))
			return;
	}

	issue = &check_issues[check_issue_count++];
	issue->file_path = strdup(file_path);
	issue->line_number = line_num;
	issue->line_content = strdup(line_content);
	issue->pattern_desc = pattern->description;
	issue->suggestion = pattern->suggestion;
	issue->doc = pattern_doc_url(pattern->description);
	issue->severity = pattern->severity;
	issue->is_syntax_error = false;

	check_counts[pattern->severity]++;
}

/** Store a syntax error found during check mode */
static void
check_mode_add_syntax_error(const char *file_path, const char *error_msg)
{
	check_issue_t *issue;
	int line_num = 0;
	const char *line_start;
	char *colon;

	if (check_issue_count >= CHECK_MAX_ISSUES)
		return;

	/* Try to extract line number from Lua error message format: "file:line: message" */
	colon = strrchr(file_path, '/');
	line_start = colon ? colon + 1 : file_path;
	colon = strstr(error_msg, line_start);
	if (colon) {
		colon = strchr(colon, ':');
		if (colon)
			line_num = atoi(colon + 1);
	}

	issue = &check_issues[check_issue_count++];
	issue->file_path = strdup(file_path);
	issue->line_number = line_num;
	issue->line_content = strdup("");
	issue->pattern_desc = strdup(error_msg);
	issue->suggestion = "Fix the syntax error before running";
	issue->severity = SEVERITY_CRITICAL;
	issue->is_syntax_error = true;

	check_counts[SEVERITY_CRITICAL]++;
}

/** Store a missing module error found during check mode */
static void
check_mode_add_missing_module(const char *source_file, int line_num,
                              const char *module_name)
{
	check_issue_t *issue;
	char desc[512];

	if (check_issue_count >= CHECK_MAX_ISSUES)
		return;

	snprintf(desc, sizeof(desc), "require('%s') - not found on this system",
	         module_name);

	issue = &check_issues[check_issue_count++];
	issue->file_path = strdup(source_file);
	issue->line_number = line_num;
	issue->line_content = strdup("");
	issue->pattern_desc = strdup(desc);
	issue->suggestion = "Install it, or check the name. Every path require() uses was searched";
	issue->severity = SEVERITY_WARNING;
	issue->is_syntax_error = true;  /* pattern_desc is dynamically allocated */

	check_counts[SEVERITY_WARNING]++;
}

/* Track if luacheck is available (checked once) */
static int luacheck_available = -1;  /* -1 = unchecked, 0 = no, 1 = yes */

/** Check if luacheck is installed */
static bool
check_luacheck_available(void)
{
	if (luacheck_available < 0) {
		/* Check if luacheck exists in PATH */
		int ret = system("command -v luacheck >/dev/null 2>&1");
		luacheck_available = (ret == 0) ? 1 : 0;
	}
	return luacheck_available == 1;
}

/** Store a luacheck issue */
static void
check_mode_add_luacheck_issue(const char *file_path, int line_num,
                              const char *code, const char *message,
                              x11_severity_t severity)
{
	check_issue_t *issue;
	char desc[512];

	if (check_issue_count >= CHECK_MAX_ISSUES)
		return;

	snprintf(desc, sizeof(desc), "[%s] %s", code, message);

	issue = &check_issues[check_issue_count++];
	issue->file_path = strdup(file_path);
	issue->line_number = line_num;
	issue->line_content = strdup("");
	issue->pattern_desc = strdup(desc);
	issue->suggestion = "See luacheck documentation for details";
	issue->severity = severity;
	issue->is_syntax_error = true;  /* pattern_desc is dynamically allocated */

	check_counts[severity]++;
}

/** Run luacheck on a file and collect issues
 * \param file_path Path to the Lua file to check
 * \return Number of issues found, or -1 if luacheck not available
 */
static int
check_mode_run_luacheck(const char *file_path)
{
	char cmd[PATH_MAX + 256];
	FILE *pipe;
	char line[1024];
	int issues_found = 0;

	if (!check_luacheck_available())
		return -1;

	/* Run luacheck with parseable output format
	 * File path must come first, then options
	 * --std luajit: use LuaJIT standard
	 * --no-color: plain text output
	 * --codes: include warning codes
	 * --quiet: don't print summary line
	 * --allow-defined-top: allow globals defined at top level (normal for rc.lua)
	 * --globals: AwesomeWM global objects
	 */
	snprintf(cmd, sizeof(cmd),
	         "luacheck '%s' --std luajit --no-color --codes --quiet "
	         "--allow-defined-top "
	         "--globals awesome client screen tag mouse root "
	         "beautiful awful gears wibox naughty menubar ruled "
	         "2>&1", file_path);

	pipe = popen(cmd, "r");
	if (!pipe)
		return -1;

	/* Parse luacheck output: "filename:line:col: (Wcode) message" */
	while (fgets(line, sizeof(line), pipe)) {
		char *colon1, *colon2, *colon3, *paren_open, *paren_close;
		char *nl;
		int line_num = 0;
		char code[16] = "";
		char *message;
		x11_severity_t severity = SEVERITY_WARNING;

		/* Skip lines that don't match the pattern */
		colon1 = strchr(line, ':');
		if (!colon1) continue;
		colon2 = strchr(colon1 + 1, ':');
		if (!colon2) continue;
		colon3 = strchr(colon2 + 1, ':');
		if (!colon3) continue;

		/* Extract line number */
		line_num = atoi(colon1 + 1);

		/* Find the code in parentheses */
		paren_open = strchr(colon3, '(');
		paren_close = paren_open ? strchr(paren_open, ')') : NULL;
		if (paren_open && paren_close) {
			size_t code_len = paren_close - paren_open - 1;
			if (code_len < sizeof(code)) {
				memcpy(code, paren_open + 1, code_len);
				code[code_len] = '\0';
			}
			message = paren_close + 2;  /* Skip ") " */
		} else {
			message = colon3 + 2;
		}

		/* Remove trailing newline */
		nl = strchr(message, '\n');
		if (nl) *nl = '\0';

		/* Determine severity based on code
		 * E = error (syntax errors, etc.)
		 * W = warning
		 */
		if (code[0] == 'E')
			severity = SEVERITY_CRITICAL;
		else
			severity = SEVERITY_WARNING;

		check_mode_add_luacheck_issue(file_path, line_num, code, message, severity);
		issues_found++;
	}

	pclose(pipe);
	return issues_found;
}

/** Check Lua syntax of a file using luaL_loadfile
 * Creates a temporary Lua state just for parsing.
 * \param file_path Path to the Lua file to check
 * \return true if syntax is valid, false if error (and adds issue)
 */
static bool
check_mode_syntax_check(const char *file_path)
{
	lua_State *L;
	int status;
	const char *err_msg;

	L = luaL_newstate();
	if (!L)
		return true;  /* Can't check, assume OK */

	status = luaL_loadfile(L, file_path);
	if (status != 0) {
		err_msg = lua_tostring(L, -1);
		if (err_msg)
			check_mode_add_syntax_error(file_path, err_msg);
		lua_close(L);
		return false;
	}

	lua_close(L);
	return true;
}

/* ANSI color codes */
#define COL_RESET   "\033[0m"
#define COL_RED     "\033[1;31m"
#define COL_YELLOW  "\033[1;33m"
#define COL_CYAN    "\033[1;36m"
#define COL_GREEN   "\033[1;32m"
#define COL_GRAY    "\033[0;37m"
#define COL_BOLD    "\033[1m"

/** Print check mode report to stdout with colors */
static void
check_mode_print_report(const char *config_path, bool use_color)
{
	int i;
	int total;
	const char *sev_colors[] = {COL_CYAN, COL_YELLOW, COL_RED};
	const char *sev_names[] = {"INFO", "WARNING", "CRITICAL"};
	const char *sev_symbols[] = {"i", "!", "X"};

	total = check_counts[0] + check_counts[1] + check_counts[2];

	printf("\n");
	if (use_color)
		printf("%ssomewm config compatibility report%s\n", COL_BOLD, COL_RESET);
	else
		printf("somewm config compatibility report\n");
	printf("====================================\n");
	printf("Config: %s\n\n", config_path);

	if (total == 0) {
		if (use_color)
			printf("%s✓ No compatibility issues found!%s\n\n", COL_GREEN, COL_RESET);
		else
			printf("✓ No compatibility issues found!\n\n");
		return;
	}

	/* Print issues grouped by severity (critical first) */
	for (int sev = SEVERITY_CRITICAL; sev >= SEVERITY_INFO; sev--) {
		bool printed_header = false;

		for (i = 0; i < check_issue_count; i++) {
			check_issue_t *issue = &check_issues[i];
			if ((int)issue->severity != sev)
				continue;

			if (!printed_header) {
				if (use_color)
					printf("%s%s %s:%s\n", sev_colors[sev],
					       sev_symbols[sev], sev_names[sev], COL_RESET);
				else
					printf("%s %s:\n", sev_symbols[sev], sev_names[sev]);
				printed_header = true;
			}

			/* File:line - description */
			if (use_color)
				printf("  %s%s:%d%s - %s\n",
				       COL_BOLD, issue->file_path, issue->line_number, COL_RESET,
				       issue->pattern_desc);
			else
				printf("  %s:%d - %s\n",
				       issue->file_path, issue->line_number,
				       issue->pattern_desc);

			/* Suggestion */
			if (use_color)
				printf("    %s→ %s%s\n", COL_GRAY, issue->suggestion, COL_RESET);
			else
				printf("    → %s\n", issue->suggestion);

			if (issue->doc) {
				if (use_color)
					printf("    %s  docs: %s%s\n", COL_GRAY,
					       issue->doc, COL_RESET);
				else
					printf("      docs: %s\n", issue->doc);
			}
		}
		if (printed_header)
			printf("\n");
	}

	/* Summary line */
	if (use_color) {
		printf("%sSummary:%s ", COL_BOLD, COL_RESET);
		if (check_counts[2] > 0)
			printf("%s%d critical%s", COL_RED, check_counts[2], COL_RESET);
		if (check_counts[1] > 0)
			printf("%s%s%d warnings%s",
			       check_counts[2] ? ", " : "",
			       COL_YELLOW, check_counts[1], COL_RESET);
		if (check_counts[0] > 0)
			printf("%s%s%d info%s",
			       (check_counts[2] || check_counts[1]) ? ", " : "",
			       COL_CYAN, check_counts[0], COL_RESET);
		printf("\n\n");
	} else {
		printf("Summary: ");
		if (check_counts[2] > 0)
			printf("%d critical", check_counts[2]);
		if (check_counts[1] > 0)
			printf("%s%d warnings",
			       check_counts[2] ? ", " : "", check_counts[1]);
		if (check_counts[0] > 0)
			printf("%s%d info",
			       (check_counts[2] || check_counts[1]) ? ", " : "",
			       check_counts[0]);
		printf("\n\n");
	}
}

/** Scan a file in check mode (all severities, no blocking) */
static void
check_mode_scan_file(const char *config_path, const char *module,
                     const char *config_dir, int depth);

/** Scan requires in check mode */
static void
check_mode_scan_requires(const char *content, const char *module,
                         const char *config_dir, const char *source_file,
                         int depth)
{
	const char *pos = content;
	char module_name[256];
	char resolved[PATH_MAX];
	int require_line = 0;

	if (depth >= PRESCAN_MAX_DEPTH)
		return;

	while (prescan_next_require(&pos, content, module, module_name,
	                            sizeof(module_name), &require_line)) {
		if (!prescan_resolve_module(module_name, resolved, sizeof(resolved))) {
			check_mode_add_missing_module(source_file, require_line,
			                              module_name);
			continue;
		}

		/* Only descend into the user's own files. Library and rock sources
		 * are not theirs to fix, and a C module is not Lua at all. */
		if (prescan_module_is_config_local(config_dir, module_name, resolved))
			check_mode_scan_file(resolved, module_name, config_dir, depth + 1);
	}
}

static void
check_mode_report_match(const char *config_path, int line_num,
                        const char *line_start, int line_len,
                        const x11_pattern_t *pattern)
{
	char line_buf[201];

	memcpy(line_buf, line_start, line_len);
	line_buf[line_len] = '\0';

	check_mode_add_issue(config_path, line_num, line_buf, pattern);
}

/** Check mode: scan a file and store all issues found
 * \param module Name the file was required as, NULL for the config file
 */
static void
check_mode_scan_file(const char *config_path, const char *module,
                     const char *config_dir, int depth)
{
	FILE *fp;
	char *content = NULL;
	long file_size;

	if (depth >= PRESCAN_MAX_DEPTH)
		return;

	if (!prescan_visit(config_path))
		return;

	/* Check Lua syntax first */
	check_mode_syntax_check(config_path);

	fp = fopen(config_path, "r");
	if (!fp)
		return;

	fseek(fp, 0, SEEK_END);
	file_size = ftell(fp);
	fseek(fp, 0, SEEK_SET);

	if (file_size <= 0 || file_size > 10 * 1024 * 1024) {
		fclose(fp);
		return;
	}

	content = malloc(file_size + 1);
	if (!content) {
		fclose(fp);
		return;
	}

	if (fread(content, 1, file_size, fp) != (size_t)file_size) {
		free(content);
		fclose(fp);
		return;
	}
	content[file_size] = '\0';
	fclose(fp);

	/* Scan for all patterns (X11 compatibility plus removed/changed APIs) */
	scan_pattern_table(config_path, content, x11_patterns, check_mode_report_match);
	scan_pattern_table(config_path, content, compat_patterns, check_mode_report_match);

	/* Recursively scan required files */
	check_mode_scan_requires(content, module, config_dir, config_path, depth);

	free(content);
}

/** Public API: Run check mode on a config file
 * \param config_path Path to the main config file
 * \param use_color Whether to use ANSI colors in output
 * \param min_severity Minimum severity for non-zero exit (0=info, 1=warning, 2=critical)
 * \return Exit code (0=ok, 1=warnings, 2=critical)
 */
int
luaA_check_config(const char *config_path, bool use_color, int min_severity)
{
	char dir_buf[PATH_MAX];
	const char *dir;
	int result;

	/* Reset state */
	check_mode_reset();
	prescan_cleanup_visited();

	/* Derive config_dir from config_path */
	strncpy(dir_buf, config_path, sizeof(dir_buf) - 1);
	dir_buf[sizeof(dir_buf) - 1] = '\0';
	dir = prescan_dirname(dir_buf);

	/* Scan the config and all its dependencies */
	prescan_resolver_init(dir);
	check_mode_scan_file(config_path, NULL, dir, 0);
	prescan_resolver_free();

	/* Run luacheck if available (gracefully skips if not installed) */
	check_mode_run_luacheck(config_path);

	/* Print the report */
	check_mode_print_report(config_path, use_color);

	/* Determine exit code based on min_severity filter.
	 * The report always shows all issues; the filter only affects exit code.
	 * min_severity: 0=info, 1=warning, 2=critical */
	{
		int highest = -1;
		if (check_counts[SEVERITY_CRITICAL] > 0)
			highest = SEVERITY_CRITICAL;
		else if (check_counts[SEVERITY_WARNING] > 0)
			highest = SEVERITY_WARNING;
		else if (check_counts[SEVERITY_INFO] > 0)
			highest = SEVERITY_INFO;

		if (highest >= 0 && highest >= min_severity)
			result = (highest == SEVERITY_CRITICAL) ? 2 : 1;
		else
			result = 0;
	}

	/* Cleanup */
	check_mode_reset();
	prescan_cleanup_visited();

	return result;
}

/** Lua 5.3/5.4 syntax error hints for helpful error messages.
 * LuaJIT is Lua 5.1 compatible, so these features cause confusing errors.
 */
typedef struct {
	const char *pattern;     /* Substring to match in error message */
	const char *feature;     /* Human-readable feature name */
	const char *workaround;  /* How to fix it */
} lua_compat_hint_t;

static const lua_compat_hint_t lua_compat_hints[] = {
	/* Lua 5.3 features */
	{"unexpected symbol near '/'", "integer division operator (//) [Lua 5.3+]",
	 "Use math.floor(a/b) instead of a//b"},
	{"unexpected symbol near '&'", "bitwise AND operator (&) [Lua 5.3+]",
	 "Use bit.band(a,b) or require('gears.bitwise').band(a,b)"},
	{"unexpected symbol near '|'", "bitwise OR operator (|) [Lua 5.3+]",
	 "Use bit.bor(a,b) or require('gears.bitwise').bor(a,b)"},
	{"unexpected symbol near '~'", "bitwise XOR/NOT operator (~) [Lua 5.3+]",
	 "Use bit.bxor(a,b) or bit.bnot(a)"},
	{"unexpected symbol near '<<'", "bitwise left shift operator (<<) [Lua 5.3+]",
	 "Use bit.lshift(a,n)"},
	{"unexpected symbol near '>>'", "bitwise right shift operator (>>) [Lua 5.3+]",
	 "Use bit.rshift(a,n)"},
	/* Lua 5.4 features */
	{"syntax error near '<'", "variable attribute (<const> or <close>) [Lua 5.4]",
	 "Remove the attribute - somewm uses LuaJIT/Lua 5.1"},
	{NULL, NULL, NULL}
};

/** Check if an error message matches a Lua 5.3/5.4 pattern and enhance it.
 * \param err Original error message
 * \param buf Buffer for enhanced message
 * \param bufsize Size of buffer
 * \return true if pattern matched and buf was filled
 */
static bool
luaA_enhance_lua_compat_error(const char *err, char *buf, size_t bufsize)
{
	const lua_compat_hint_t *hint;

	if (!err)
		return false;

	for (hint = lua_compat_hints; hint->pattern != NULL; hint++) {
		if (strstr(err, hint->pattern) != NULL) {
			snprintf(buf, bufsize,
			         "%s\n\n"
			         "*** Modern Lua Syntax Detected ***\n"
			         "Feature: %s\n"
			         "somewm uses %s (Lua 5.1 compatible)\n"
			         "Workaround: %s",
			         err, hint->feature, LUA_VERSION, hint->workaround);
			return true;
		}
	}
	return false;
}

/** Record the top of the GLib source id space. Sources at or below it are
 * C-owned and must survive luaA_cleanup_stale_glib_sources(). */
void
luaA_record_glib_source_baseline(void)
{
	GSource *probe = g_idle_source_new();
	guint id = g_source_attach(probe, g_main_context_default());
	g_source_destroy(probe);
	g_source_unref(probe);
	globalconf.glib_source_baseline = id;
}

/* The refresh source and the Wayland source, the only two C-owned sources
 * attached above the baseline. Both live for the process. */
static GSource *glib_source_protected[2];

/** Exempt a C-owned GLib source from luaA_cleanup_stale_glib_sources().
 *
 * The sweep decides what is Lua's by source id, which only works while every
 * C source is attached before the baseline. These two are not: they are
 * attached after the first config has loaded, because dispatching client
 * events or a refresh mid-config would be worse.
 */
void
luaA_glib_source_protect(GSource *source)
{
	for (size_t i = 0; i < countof(glib_source_protected); i++) {
		if (!glib_source_protected[i]) {
			glib_source_protected[i] = source;
			return;
		}
	}
	warn("no room to protect a GLib source from the reload sweep");
}

static bool
glib_source_is_protected(GSource *source)
{
	for (size_t i = 0; i < countof(glib_source_protected); i++)
		if (glib_source_protected[i] == source)
			return true;
	return false;
}

/** Let the Lgi closure guard dispatch closures of the current generation.
 * Every generation bump must be followed by one of these once the new Lua
 * state is stable, or the guard silently drops every lgi callback. */
static void
luaA_lgi_guard_mark_ready(void)
{
	void (*ready)(void) = dlsym(RTLD_DEFAULT, "lgi_guard_mark_ready");
	if (ready)
		ready();
}

/** Destroy any GLib source the state being torn down still owns, and bump the
 * Lgi closure guard generation.
 *
 * A backstop, not the mechanism. Every module that arms a source releases it
 * on "exit" (see lua/gears/timer.lua), so on a config that honours the
 * contract this finds nothing, and the count below says so on every reload.
 * A non-zero count names a module that did not release what it registered:
 * a source can hold an lgi ffi closure after its Lua state has closed.
 * Sweeping those sources prevents repeated dispatch and also protects
 * configurations running without the closure guard.
 *
 * The config-timeout path is the exception that keeps this here. It aborts a
 * state mid-execution and cannot emit "exit" at all, so nothing releases and
 * the sweep is all there is.
 *
 * \param label Caller label for the log message (e.g. "config-timeout" or "hot-reload").
 * \param exit_emitted Whether the caller gave Lua its chance to release, and so
 * whether a source found here is a broken contract or the expected case.
 */
static void
luaA_cleanup_stale_glib_sources(const char *label, bool exit_emitted)
{
	/* Everything Lua attached has an id in [baseline+1, probe_id-1]. Probe
	 * first for the exact upper bound rather than guessing it. */
	{
		GMainContext *ctx = g_main_context_default();
		guint baseline = globalconf.glib_source_baseline;
		GSource *probe = g_idle_source_new();
		guint upper = g_source_attach(probe, ctx);
		g_source_destroy(probe);
		g_source_unref(probe);

		guint removed = 0;
		for (guint id = baseline + 1; id < upper; id++) {
			GSource *src = g_main_context_find_source_by_id(ctx, id);

			/* The reload runs from inside a GLib idle of its own,
			 * which is above the baseline and still attached. */
			if (!src || src == g_main_current_source()
			    || glib_source_is_protected(src))
				continue;

			g_source_destroy(src);
			removed++;
		}
		globalconf.glib_source_baseline = upper;
		fprintf(stderr, "somewm: %s: removed %u stale GLib sources "
			"(baseline=%u, new_baseline=%u)\n", label, removed, baseline, upper);
		if (removed > 0 && exit_emitted)
			fprintf(stderr, "somewm: %s: WARNING: %u GLib source(s) "
				"outlived the state that created them; a module "
				"did not release what it registered on \"exit\"\n",
				label, removed);
	}

	/* Bump the Lgi closure generation, so a closure this state created is a
	 * no-op until the rebuilt one is ready. Without the guard preloaded the
	 * process runs on the release contract alone: no canary for a module
	 * that breaks it, and no closure census at the close below. */
	{
		void (*bump)(void) = dlsym(RTLD_DEFAULT, "lgi_guard_bump_generation");
		if (bump) {
			bump();
		} else {
			fprintf(stderr, "somewm: %s: lgi_closure_guard.so not "
				"preloaded, stale-closure canary is off\n", label);
		}
	}
}

/** Drop every C-held reference into a Lua state that is about to go away.
 *
 * Both paths that rebuild the state run this: luaA_hot_reload() and the
 * config-timeout abort inside luaA_loadrc(). They used to keep two
 * hand-written copies of the list, which drifted by four calls.
 *
 * Nothing here may emit a signal on a state that siglongjmp left mid-execution,
 * which is what lua_safe says. The "exit" signal is the caller's job for the
 * same reason: only the reload path can emit it.
 *
 * \param L The state being torn down.
 * \param lua_safe Whether L can still run Lua. False from the config-timeout
 * abort, true from the reload.
 */
static void
luaA_state_teardown_lua(lua_State *L, bool lua_safe)
{
	/* Release every C-held ref into the state being closed. Each unrefs
	 * against L and nowhere else: a ref taken here is an integer slot in
	 * this state's registry, and unreffing it against the state that
	 * replaces it frees an unrelated live slot. */
	a_dbus_hot_reload(L);
	idle_timeouts_hot_reload(L);
	luaA_gesture_hot_reload(L);
	luaA_root_hot_reload(L);
	luaA_mouse_hot_reload(L);
	keygrabber_hot_reload(L);
	mousegrabber_hot_reload(L);
	selection_getter_hot_reload(L);
	selection_watcher_hot_reload(L);
	selection_acquire_hot_reload(L);
	selection_transfer_hot_reload(L);

	/* After the grabbers: the deactivate path ends in motionnotify(), which
	 * would otherwise dispatch a mousegrabber callback mid-teardown. */
	lock_hot_reload(L, lua_safe);

	/* Invalidate spawn exit callbacks so they don't try to call
	 * stale registry refs in the new Lua state. */
	spawn_invalidate_callbacks(L);

	/* Wipe C-level signal/class arrays (no luaL_unref, just frees C memory).
	 * Class signals must be wiped so the new state doesn't fire stale handlers.
	 * Also resets the luaA_classes registry so class_setup doesn't duplicate. */
	luaA_signal_cleanup();
	luaA_class_cleanup_all();
}

/** The half of the teardown that releases C-side registrations outliving the
 * state: GLib sources, closure generations, the pending event queue.
 *
 * Split from luaA_state_teardown_lua() because the reload path snapshots
 * screens, clients and tags between the two.
 *
 * \param L The state being torn down, for the queued events' refs.
 * \param label Caller label for the source sweep's log line.
 * \param exit_emitted Whether the caller emitted "exit" first. Only the reload
 * path can: an aborted config is not safe to run handlers on.
 */
static void
luaA_state_teardown_c(lua_State *L, const char *label, bool exit_emitted)
{
    declare_state_clear();
	/* lua_close() dlcloses the C modules the state loaded, and
	 * libgirepository cannot survive an unload/reload cycle (GType
	 * registration is process-global). Pin lgi's libraries resident
	 * before the state goes away. */
	somewm_pin_lgi_libs();

	/* Layer surfaces last: detaching earlier would make layer_keyboard_focus() take
	 * the no-Lua-object branch mid-teardown, which force-grants keyboard
	 * focus to whichever surface asked for it. */
	layer_surface_hot_reload_detach();

	/* Monitor.output points into the state being torn down. */
	luaA_output_hot_reload_detach();

	/* Cancel compositor-owned GLib sources that have IDs above baseline
	 * (e.g., activation token timeouts). These are C callbacks, not Lua,
	 * but their IDs fall in the scan range and must not be destroyed. */
	activation_tokens_cancel_all();

	/* Same reason: the xkb refresh idle is C-owned and above the baseline,
	 * and the sweep would leave its pending latch set forever. */
	xkb_reset_pending();

	/* Drop any pending restart idle queued before a config-timeout abort. */
	if (hot_reload_idle_id != 0) {
		g_source_remove(hot_reload_idle_id);
		hot_reload_idle_id = 0;
	}

	/* Disarm compositor key repeat on the Wayland loop so a held binding
	 * from the old state cannot keep firing into the rebuilt state. */
	input_cancel_key_repeat();

	/* Remove stale GLib sources and bump Lgi closure generation. */
	luaA_cleanup_stale_glib_sources(label, exit_emitted);

	/* Discard any events queued against the old state, releasing their refs
	 * against L while it is still the state that owns them. */
	some_event_queue_reset(L);
}

/** Drop every C-side pointer into the object population of a state about to
 * close: the tag, screen and drawin arrays plus the loose pointers into them.
 * The userdata behind these pointers dies with lua_close(), but the arrays
 * live on in globalconf and the first EWMH update, workarea walk or pointer
 * motion after the rebuild would dereference them.
 *
 * Clients must already be detached. Runs after any snapshotting, before
 * luaA_state_teardown_c().
 */
static void
luaA_state_drop_object_pointers(void)
{
	/* The close frees the screen userdata a screen node names as owner.
	 * The reload has already handed the nodes it keeps to the new screens. */
	foreach(s, globalconf.screens) screen_node_destroy(*s);
	globalconf.tags.len = 0;
	globalconf.screens.len = 0;

	/* drawable_under_mouse was luaA_object_ref'd, so it is dropped without
	 * unref like every other old-state ref; event.c would otherwise push
	 * and unref it against the new state on the next pointer motion. */
	globalconf.drawable_under_mouse = NULL;
	globalconf.mouse_under.type = UNDER_NONE;
	globalconf.mouse_under.ptr.client = NULL;
	globalconf.primary_screen = NULL;

	/* Retire the renderer's view of the old drawins now, or their retained
	 * leaves persist as duplicates behind the ones the rebuilt state
	 * creates. */
	foreach(d, globalconf.drawins) {
		drawin_t *w = *d;
		node_destroy(w->node);
		w->node = NULL;
	}
	globalconf.drawins.len = 0;
	declare_mark_all_dirty();

	/* Reset screen_refs before closing (entries become invalid) */
	luaA_screen_refs_reset();
}

/* Snapshot of one client, taken while the Lua state that owns its userdata is
 * torn down and replayed into the state that replaces it. */
typedef struct {
	/* Full copy of client_t fields we need to preserve */
	client_t data;
	/* Whether the surface was mapped before the reload. */
	bool was_mapped;
	/* Screen index for remapping (0-based, -1 if none) */
	int screen_index;
	/* Was this the focused client? */
	bool was_focused;
	/* transient_for client ID (since pointer becomes invalid after lua_close) */
	uint32_t transient_for_id;
	bool has_transient_for;
	char **tag_names;
	int num_tag_names;
} client_snapshot_t;

static void
client_snapshots_free(client_snapshot_t *snaps, int count)
{
	for (int i = 0; i < count; i++) {
		for (int j = 0; j < snaps[i].num_tag_names; j++)
			free(snaps[i].tag_names[j]);
		free(snaps[i].tag_names);
	}
	free(snaps);
}

/** Detach every client from wlroots and copy it to heap snapshots.
 *
 * client_t is Lua userdata with embedded wl_listener fields, so a state swap
 * has to unhook them first or the listener links dangle. Owned resources are
 * NULLed in the userdata and owned by the snapshot from here on, so client_wipe
 * is safe when GC or lua_close reaches the old object.
 *
 * Leaves globalconf empty of clients: the snapshots are the only handle on them
 * until clients_restore() runs.
 *
 * \param out Receives snapshots to release with client_snapshots_free(), or NULL.
 * \param out_num_clients Receives the number of managed clients in globalconf.clients.
 * \param out_total Receives the total number of snapshots, including unmapped XWayland clients.
 * \return false if snapshots or tag names could not be allocated.
 */
static bool
clients_detach(client_snapshot_t **out, int *out_num_clients, int *out_total)
{
	int num_clients = globalconf.clients.len;
	int total = num_clients + wl_list_length(&unmapped_clients);
	client_snapshot_t *snaps = NULL;
	int i, j;

	*out = NULL;
	*out_num_clients = 0;
	*out_total = 0;

	if (total > 0) {
		snaps = calloc(total, sizeof(client_snapshot_t));
		if (!snaps)
			return false;
	}

	/* Allocate tag names before detaching anything so failure leaves clients live. */
	for (i = 0; i < num_clients; i++) {
		client_t *c = globalconf.clients.tab[i];
		client_snapshot_t *snap = &snaps[i];
		int count = 0;

		foreach(tag, globalconf.tags)
			if ((*tag)->name && is_client_tagged(c, *tag))
				count++;
		if (!count)
			continue;
		snap->tag_names = calloc(count, sizeof(char *));
		if (!snap->tag_names)
			goto fail;
		foreach(tag, globalconf.tags) {
			if (!(*tag)->name || !is_client_tagged(c, *tag))
				continue;
			char *name = strdup((*tag)->name);
			if (!name)
				goto fail;
			snap->tag_names[snap->num_tag_names++] = name;
		}
	}

	for (i = 0; i < total; i++) {
		client_t *c;
		if (i < num_clients)
			c = globalconf.clients.tab[i];
		else
			c = wl_container_of(unmapped_clients.next, c, unmapped_link);
		client_snapshot_t *snap = &snaps[i];

		/* Remove all wlroots listeners */
		client_remove_all_listeners(c);

		for (j = 0; j < CLIENT_TITLEBAR_COUNT; j++) {
			if (c->titlebar[j].drawable) {
				node_destroy(c->titlebar[j].drawable->node);
				c->titlebar[j].drawable->node = NULL;
			}
			widget_nodes_clear(&c->titlebar[j].widgets);
		}

		/* Copy entire client_t via memcpy */
		memcpy(&snap->data, c, sizeof(client_t));
		/* The slot belongs to the state being closed; the rule sets the shape
		 * again on request::manage. */
		snap->data.shape_ref = 0;
		if (c->node)
			c->node->owner = &snap->data;
		if (c->surface_node)
			c->surface_node->owner = &snap->data;
		c->node = NULL;
		c->surface_node = NULL;
		for (j = 0; j < CLIENT_TITLEBAR_COUNT; j++)
			c->titlebar[j].drawable = NULL;
		snap->was_mapped = some_client_is_mapped(c);
		snap->was_focused = (globalconf.focus.client == c);

		/* Find screen index */
		snap->screen_index = -1;
		if (c->screen) {
			for (j = 0; j < globalconf.screens.len; j++) {
				if (globalconf.screens.tab[j] == c->screen) {
					snap->screen_index = j;
					break;
				}
			}
		}

		/* Save transient_for ID before we lose access to old pointers */
		snap->has_transient_for = (c->transient_for != NULL);
		snap->transient_for_id = c->transient_for ? c->transient_for->id : 0;

		/* Update surface->data back-pointer to snapshot.
		 * If a wlroots event fires between now and re-registration,
		 * the handler (e.g. destroynotify) will find the snapshot copy. */
		if (c->client_type == XDGShell) {
			if (c->surface.xdg)
				c->surface.xdg->data = &snap->data;
		}
		else {
			if (c->surface.xwayland)
				c->surface.xwayland->data = &snap->data;
		}

		/* NULL out owned resources in the OLD Lua userdata so that
		 * client_wipe (called during lua_close GC) doesn't free them.
		 * The snapshot's copy holds the real pointers. */
		c->name = NULL;
		c->alt_name = NULL;
		c->class = NULL;
		c->instance = NULL;
		c->icon_name = NULL;
		c->alt_icon_name = NULL;
		c->machine = NULL;
		c->startup_id = NULL;
		c->xproperties = NULL;
		c->role = NULL;
		c->keys.tab = NULL; c->keys.len = c->keys.size = 0;
		c->icons.tab = NULL; c->icons.len = c->icons.size = 0;
		c->buttons.tab = NULL; c->buttons.len = c->buttons.size = 0;
		c->protocols.atoms = NULL; c->protocols.atoms_len = 0;
		/* The rebuilt client starts with a fresh native shadow descriptor. */
		memset(&c->shadow, 0, sizeof(c->shadow));
	}

	globalconf.clients.len = 0;
	globalconf.focus.client = NULL;

	*out = snaps;
	*out_num_clients = num_clients;
	*out_total = total;
	return true;

fail:
	client_snapshots_free(snaps, total);
	return false;
}

/** Re-create snapshotted clients as userdata in a fresh Lua state and hook
 * their wlroots listeners back up.
 *
 * \param L The fresh state.
 * \param snaps Snapshots from clients_detach(), in their original order.
 * \param num_clients How many snapshots belong to globalconf.clients.
 * \param total Total snapshots, including unmapped XWayland clients.
 */
static void
clients_restore(lua_State *L, client_snapshot_t *snaps, int num_clients, int total)
{
	/* The first num_clients snapshots restore globalconf.clients in order.
	 * The remaining snapshots still own wlroots listeners, but stay off
	 * globalconf.clients until they map again. */
	int base = globalconf.clients.len;
	int focused_idx = -1;
	int i, j;

	for (i = 0; i < total; i++) {
		client_snapshot_t *cs = &snaps[i];
		client_t *c;
		signal_array_t fresh_signals;

		c = client_new(L);
		fresh_signals = c->signals;
		memcpy(c, &cs->data, sizeof(client_t));
		if (c->node)
			c->node->owner = c;
		if (c->surface_node)
			c->surface_node->owner = c;
		c->signals = fresh_signals;

		/* Clear all Lua userdata pointers from the old state.
		 * These survive memcpy but reference dead Lua objects.
		 * Layout/placement/rules code crashes on stale drawables. */
		c->buttons.tab = NULL; c->buttons.len = c->buttons.size = 0;
		c->keys.tab = NULL; c->keys.len = c->keys.size = 0;
		c->toplevel_handle = NULL;
		c->screen = NULL;
		c->transient_for = NULL;
		client_update_layer(c);
		for (j = 0; j < CLIENT_TITLEBAR_COUNT; j++) {
			c->titlebar[j].drawable = NULL;
			c->titlebar[j].size = 0;
		}

		/* Re-register wlroots listeners */
		client_reregister_listeners(c);

		/* Update surface->data to point to new userdata */
		if (c->client_type == XDGShell) {
			if (c->surface.xdg)
				c->surface.xdg->data = c;
		}
		else {
			if (c->surface.xwayland)
				c->surface.xwayland->data = c;
		}

		/* Reference and push to arrays */
		lua_pushvalue(L, -1);
		luaA_object_ref(L, -1);
		if (i < num_clients) {
			client_array_append(&globalconf.clients, c);
		} else {
			wl_list_insert(&unmapped_clients, &c->unmapped_link);
		}

		if (i < num_clients && cs->was_focused)
			focused_idx = i;

		lua_pop(L, 1);
	}

	/* Remap transient_for pointers using saved client IDs */
	for (i = 0; i < num_clients; i++) {
		if (!snaps[i].has_transient_for)
			continue;
		for (j = 0; j < num_clients; j++) {
			if (snaps[j].data.id == snaps[i].transient_for_id) {
				globalconf.clients.tab[base + i]->transient_for =
					globalconf.clients.tab[base + j];
				client_update_layer(globalconf.clients.tab[base + i]);
				break;
			}
		}
	}

	ewmh_stacking_changed();

	/* Restore focus */
	if (focused_idx >= 0)
		globalconf.focus.client = globalconf.clients.tab[base + focused_idx];
}

void
luaA_loadrc(void)
{
	char xdg_config_path[512];
	const char *xdg_config_home;
	const char *home;
	const char *config_paths[8] = {NULL};
	int path_count = 0;
	volatile int loaded = 0;  /* volatile: may be modified across siglongjmp */
	volatile int timed_out = 0;
	int load_result;
	int i;
	struct sigaction sa, old_sa;

	if (!globalconf_L) {
		fprintf(stderr, "somewm: Lua not initialized, cannot load config\n");
		return;
	}

	/* The config-timeout abort retries inside this call and keeps its error. */
	luaA_load_report_wipe();

	/* If custom config path was specified via -c flag, use only that */
	if (custom_confpath) {
		config_paths[path_count++] = custom_confpath;
		config_paths[path_count] = NULL;
	} else if (force_default_config) {
		/* -c NONE: skip user config entirely, load only the bundled default.
		 * Mirrors `nvim -u NONE` for quick "is it my config?" debugging. */
		config_paths[path_count++] = DATADIR "/somewm/somewmrc.lua";
		config_paths[path_count++] = "./somewmrc.lua";  /* dev fallback */
		config_paths[path_count] = NULL;
	} else {
		/* Build config search path following AwesomeWM pattern:
		 * 1. $XDG_CONFIG_HOME/somewm/rc.lua or ~/.config/somewm/rc.lua
		 * 2. ~/.config/awesome/rc.lua (AwesomeWM compatibility)
		 * 3. SYSCONFDIR/xdg/somewm/rc.lua (installed example)
		 * 4. DATADIR/somewm/somewmrc.lua (installed fallback)
		 */

		/* XDG user config - somewm takes priority */
		xdg_config_home = getenv("XDG_CONFIG_HOME");
		if (xdg_config_home && xdg_config_home[0] != '\0') {
			snprintf(xdg_config_path, sizeof(xdg_config_path), "%s/somewm/rc.lua", xdg_config_home);
			config_paths[path_count++] = xdg_config_path;
		} else {
			home = getenv("HOME");
			if (home && home[0] != '\0') {
				snprintf(xdg_config_path, sizeof(xdg_config_path), "%s/.config/somewm/rc.lua", home);
				config_paths[path_count++] = xdg_config_path;
			}
		}

		/* AwesomeWM compatibility - check ~/.config/awesome/rc.lua */
		home = getenv("HOME");
		if (home && home[0] != '\0') {
			static char awesome_config_path[512];
			snprintf(awesome_config_path, sizeof(awesome_config_path), "%s/.config/awesome/rc.lua", home);
			config_paths[path_count++] = awesome_config_path;
		}

		/* System-wide installed example config (XDG compliant) */
		config_paths[path_count++] = SYSCONFDIR "/xdg/somewm/rc.lua";

		/* Local fallback for development (check current directory) */
		config_paths[path_count++] = "./somewmrc.lua";

		/* System-wide fallback */
		config_paths[path_count++] = DATADIR "/somewm/somewmrc.lua";

		config_paths[path_count] = NULL;
	}

	/* Set up SIGALRM handler for config loading timeout.
	 * This allows graceful fallback when configs hang (e.g., blocking io.popen). */
	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = config_timeout_handler;
	sa.sa_flags = 0;  /* NO SA_RESTART - we want syscalls interrupted */
	sigemptyset(&sa.sa_mask);

	/* Try to load config file */
	for (i = 0; config_paths[i] != NULL; i++) {
		/* Warn about X11 patterns. Advisory only: a config that really
		 * hangs is caught by the load alarm below. */
		luaA_prescan_config(config_paths[i], NULL);

		/* Use luaL_loadfile + lua_pcall with traceback for better errors */
		load_result = luaL_loadfile(globalconf_L, config_paths[i]);
		if (load_result != 0) {
			/* File doesn't exist or syntax error */
			const char *err = lua_tostring(globalconf_L, -1);
			char enhanced_err[2048];

			/* Check if this is just "file not found" - that's expected in fallback chain,
			 * not an error worth notifying about. Only real errors (syntax, etc.) should
			 * trigger notifications. */
			int is_file_not_found = (strstr(err, "cannot open") != NULL ||
			                         strstr(err, "No such file") != NULL);

			/* Check for Lua 5.3/5.4 syntax and provide helpful message */
			if (luaA_enhance_lua_compat_error(err, enhanced_err, sizeof(enhanced_err))) {
				luaA_startup_error(enhanced_err);
				fprintf(stderr, "somewm: error loading %s:\n%s\n",
					config_paths[i], enhanced_err);
				fprintf(stderr, "somewm: trying alternate configs...\n");
			} else if (!is_file_not_found) {
				/* Real error (syntax error, etc.) - notify user */
				luaA_startup_error(err);
				fprintf(stderr, "somewm: error loading %s: %s\n",
					config_paths[i], err);
				fprintf(stderr, "somewm: trying alternate configs...\n");
			}
			/* For file-not-found, silently try next config */
			lua_pop(globalconf_L, 1);
			continue;
		}

		/* Add config directory to package.path so require() can find local modules
		 * (AwesomeWM compatibility - allows require("src.theme.user_variables")) */
		{
			char config_dir[PATH_MAX];

			strncpy(config_dir, config_paths[i], sizeof(config_dir) - 1);
			config_dir[sizeof(config_dir) - 1] = '\0';
			luaA_prepend_module_dir(globalconf_L, prescan_dirname(config_dir));
		}

		/* Set conffile path BEFORE execution (AwesomeWM pattern) */
		luaA_awesome_set_conffile(globalconf_L, config_paths[i]);

		/* Push error handler BEFORE chunk (AwesomeWM pattern) */
		lua_pushcfunction(globalconf_L, luaA_dofunction_on_error);
		lua_insert(globalconf_L, -2);   /* Insert error handler before chunk */

		/* Set up timeout for config execution.
		 * This catches hanging configs (infinite loops, multiple blocking calls).
		 * Uses siglongjmp for reliable abort - lua_sethook doesn't work with LuaJIT. */
		config_timeout_fired = 0;
		config_timeout_L = globalconf_L;
		sigaction(SIGALRM, &sa, &old_sa);

		/* Set up jump point for timeout abort */
		if (sigsetjmp(config_timeout_jmp, 1) != 0) {
			client_snapshot_t *snaps = NULL;
			int num_snaps = 0;

			/* We jumped here from signal handler - config timed out */
			config_timeout_jmp_valid = 0;
			alarm(0);
			sigaction(SIGALRM, &old_sa, NULL);
			config_timeout_L = NULL;
			timed_out = 1;

			fprintf(stderr, "somewm: config %s FORCEFULLY ABORTED after timeout\n",
			        config_paths[i]);

			/* CRITICAL: Lua state is corrupted after siglongjmp.
			 * We must recreate it before trying the next config.
			 *
			 * No signals here: running Lua on a state aborted
			 * mid-execution is off the table, so this path skips
			 * the "exit" the reload path emits first. The
			 * teardown's registry writes below are best-effort C
			 * API calls against a state that is about to be closed
			 * anyway.
			 *
			 * The GLib source sweep comes later, with the rest of
			 * the C-side teardown. Nothing its sources could
			 * dispatch runs in between: sources only run from the
			 * main loop, which this path does not reach until the
			 * retried config is loaded. */

			/* Stop GC first: siglongjmp may have interrupted the
			 * interpreter mid-allocation or mid-GC-cycle, and the
			 * registry writes below could otherwise trigger a GC
			 * step on that heap. The close still runs finalizers
			 * on it, which is the residual risk either way. */
			lua_gc(globalconf_L, LUA_GCSTOP, 0);

			luaA_state_teardown_lua(globalconf_L, false);

			/* At startup there are no clients yet. Reached from a hot
			 * reload there are, and they are userdata with live wlroots
			 * listeners embedded, which the close below would free out
			 * from under wlroots. Same detach and replay the reload
			 * does. */
			int num_clients = 0;
			if (!clients_detach(&snaps, &num_clients, &num_snaps)) {
				/* Only reachable with clients open, so only from
				 * a reload, so the main loop is running and the
				 * quit lands. Carrying on would close the state
				 * with the clients still attached, leaving every
				 * wlroots listener pointing into freed userdata. */
				fprintf(stderr, "somewm: config-timeout: FATAL: "
					"failed to allocate client snapshots, "
					"quitting\n");
				some_compositor_quit();
				break;
			}

			/* Same story for tags, drawins and the loose object
			 * pointers: the close frees their userdata while the
			 * globalconf arrays keep the pointers, and the first
			 * EWMH update after recovery walks them. */
			luaA_state_drop_object_pointers();

			luaA_state_teardown_c(globalconf_L, "config-timeout", false);
			lua_close(globalconf_L);
			globalconf_L = NULL;
			globalconf.L = NULL;

			/* Reinitialize fresh Lua state */
			globalconf_L = luaA_create_fresh_state();

			if (!globalconf_L) {
				fprintf(stderr, "somewm: FATAL: failed to reinitialize Lua after timeout\n");
				client_snapshots_free(snaps, num_snaps);
				break;
			}

			/* lua_close() freed every screen and output userdata while
			 * their C-side ref arrays and the Monitor structs lived on.
			 * Rebuild them, or the retried config starts with no screens
			 * at all. */
			luaA_screen_hot_reload(globalconf_L);
			luaA_output_hot_reload(globalconf_L);

			clients_restore(globalconf_L, snaps, num_clients, num_snaps);
			client_snapshots_free(snaps, num_snaps);

			/* Record the error for notification */
			luaA_startup_error("Config loading timed out (exceeded 10 seconds)");

			continue;
		}
		config_timeout_jmp_valid = 1;

		alarm(10);  /* 10 second timeout */

		/* Execute with protected call using error handler */
		if (lua_pcall(globalconf_L, 0, 0, -2) == 0) {
			config_timeout_jmp_valid = 0;
			/* Success - cancel timeout and restore signal handler */
			alarm(0);
			sigaction(SIGALRM, &old_sa, NULL);
#ifdef LUAJIT_VERSION
			luaJIT_setmode(globalconf_L, 0, LUAJIT_MODE_ON);
#endif
			config_timeout_L = NULL;

			lua_pop(globalconf_L, 1);  /* Pop error handler */

			log_info("loaded config from %s", config_paths[i]);

			/* Automatically load IPC module for CLI support (somewm extension) */
			lua_getglobal(globalconf_L, "require");
			lua_pushstring(globalconf_L, "awful.ipc");
			if (lua_pcall(globalconf_L, 1, 0, 0) != 0) {
				fprintf(stderr, "Warning: Failed to load IPC module: %s\n",
					lua_tostring(globalconf_L, -1));
				lua_pop(globalconf_L, 1);
			}

			/* Load shadow defaults from beautiful theme */
			shadow_load_beautiful_defaults(globalconf_L);

			loaded = 1;
			break;
		} else {
			const char *err;

			/* Error - cancel timeout and restore signal handler */
			config_timeout_jmp_valid = 0;
			alarm(0);
			sigaction(SIGALRM, &old_sa, NULL);
#ifdef LUAJIT_VERSION
			luaJIT_setmode(globalconf_L, 0, LUAJIT_MODE_ON);
#endif
			config_timeout_L = NULL;

			/* Runtime error - already handled by error handler */
			err = lua_tostring(globalconf_L, -1);

			/* Check if this was a timeout */
			if (config_timeout_fired) {
				fprintf(stderr, "somewm: config %s timed out after 10 seconds\n",
					config_paths[i]);
				fprintf(stderr, "somewm: check for blocking io.popen() or os.execute() calls\n");
			}

			/* Accumulate runtime error for naughty notification */
			luaA_startup_error(err);

			/* Every candidate's failure prints, not just the first:
			 * a fallback that dies silently leaves "FATAL: no
			 * working Lua config found" with no way to tell why. */
			if (!config_timeout_fired) {
				fprintf(stderr, "somewm: error executing %s:\n%s\n",
					config_paths[i], err);
				fprintf(stderr, "somewm: trying alternate configs...\n");
			}
			lua_pop(globalconf_L, 2);  /* Pop error and error handler */

			/* Clear naughty from package.loaded so it reloads fresh in the
			 * fallback config. This is necessary so naughty/init.lua runs
			 * again and can check startup_errors. We can't recreate the
			 * entire Lua state because screens are already registered. */
			lua_getglobal(globalconf_L, "package");
			lua_getfield(globalconf_L, -1, "loaded");
			lua_pushnil(globalconf_L);
			lua_setfield(globalconf_L, -2, "naughty");
			lua_pushnil(globalconf_L);
			lua_setfield(globalconf_L, -2, "naughty.core");
			lua_pushnil(globalconf_L);
			lua_setfield(globalconf_L, -2, "naughty.init");
			lua_pop(globalconf_L, 2);  /* Pop loaded and package */

			continue;  /* Try next config */
		}
	}

	/* The timeout sweep bumped the guard generation, so every closure the
	 * config that did load created is stuck on a generation the guard refuses
	 * to dispatch. The only other caller marks the generation ready at the end
	 * of a hot reload, which may never happen. */
	if (loaded && timed_out)
		luaA_lgi_guard_mark_ready();

	if (!loaded) {
		fprintf(stderr, "somewm: FATAL: no working Lua config found!\n");
		fprintf(stderr, "somewm: tried:\n");
		for (i = 0; config_paths[i] != NULL; i++) {
			fprintf(stderr, "  - %s\n", config_paths[i]);
		}
	}
}

/* ============================================================================
 * Lua State Recreation (for config timeout recovery)
 * ============================================================================ */

/** Create a fresh Lua state with all modules registered.
 * This is used when config loading times out and we need to try the next config.
 * It creates a new Lua state and registers all modules, but does NOT reset
 * globalconf arrays (no clients exist during initial config loading anyway).
 *
 * \return The new Lua state, or NULL on failure
 */
static lua_State *
luaA_create_fresh_state(void)
{
	lua_State *L;

	/* Create fresh Lua state */
	L = luaL_newstate();
	if (!L) {
		fprintf(stderr, "somewm: failed to create new Lua state\n");
		return NULL;
	}

	/* Update global pointers */
	globalconf_L = L;
	globalconf.L = L;

	luaA_register_state(L);

	/* Reached from luaA_hot_reload(), directly or through a config-timeout
	 * abort inside it. Set the flag before any config runs, so a config
	 * loaded on the abort path sees the same awesome._restart a config
	 * loaded on the normal path does. */
	if (globalconf.hot_reload_in_progress) {
		lua_getglobal(L, "awesome");
		if (lua_istable(L, -1)) {
			lua_pushboolean(L, 1);
			lua_setfield(L, -2, "_restart");
		}
		lua_pop(L, 1);
	}

	return L;
}

/* ============================================================================
 * Hot-Reload: In-process Lua state rebuild
 * ============================================================================
 *
 * Tears down the Lua VM, creates a fresh one, re-executes rc.lua, and
 * re-announces existing clients - all while wlroots keeps running and
 * Wayland clients survive.
 *
 * The key insight: client_t is Lua userdata with embedded wl_listener fields.
 * If lua_close() frees the userdata, the listener links dangle and wlroots
 * crashes. So we must:
 * 1. Detach all listeners from wlroots signals (client_remove_all_listeners)
 * 2. Copy client state to heap snapshots
 * 3. NULL owned resources in old userdata so client_wipe is safe during GC
 * 4. Close old Lua state
 * 5. Create fresh Lua state, recreate objects, reattach listeners
 */

/* Snapshot structs for preserving state across Lua state rebuild.
 * client_snapshot_t is above luaA_loadrc(), which needs the same detach. */

typedef struct {
	struct node *node;
	Monitor *monitor;
	int index;
	struct wlr_box geometry;
	struct wlr_box workarea;
	char *name;
	screen_lifecycle_t lifecycle;
} screen_snapshot_t;

typedef struct {
	/* Owns the name string (transferred from old tag_t to prevent
	 * double-free during GC). Freed in cleanup. */
	char *name;
} tag_snapshot_t;

typedef struct {
	char *bus_name;
	char *object_path;
} systray_snapshot_t;

/** Perform in-process hot-reload of the Lua state.
 * Must be called from an idle callback, NOT from within a Lua pcall.
 */
void
luaA_hot_reload(void)
{
	lua_State *L = globalconf_get_lua_State();
	int i;

	/* Snapshot arrays */
	client_snapshot_t *client_snaps = NULL;
	int num_clients = 0;
	int num_client_snaps = 0;
	screen_snapshot_t *screen_snaps = NULL;
	int num_screens = 0;
	tag_snapshot_t *tag_snaps = NULL;
	int num_tags = 0;
	systray_snapshot_t *systray_snaps = NULL;
	int num_systray = 0;

	if (!L) {
		fprintf(stderr, "somewm: hot-reload: no Lua state to reload\n");
		return;
	}

	fprintf(stderr, "somewm: hot-reload: starting in-process Lua state rebuild\n");

	/* Set before anything else runs the main loop, so a restart queued
	 * while this one is under way is dropped rather than nested. */
	globalconf.hot_reload_in_progress = true;

	/* Disarm any repeating binding (e.g. a held reload shortcut) before
	 * the "exit" drain loop turns the Wayland event loop. */
	input_cancel_key_repeat();

	/* Freeze GC immediately. Lgi closures store a lua_State* (coroutine)
	 * in their FfiClosureBlock. If GC collects a coroutine, Lgi's
	 * closure_invalidate sets block->L = NULL. Any subsequent GLib dispatch
	 * of that closure SEGVs on lua_status(NULL). Freezing GC before ANY
	 * teardown ensures no Lua objects are collected during or after reload. */
	lua_gc(L, LUA_GCSTOP, 0);

	/* ================================================================
	 * Phase A: Teardown - clean up Lua-owned state
	 * ================================================================ */

	/* Snapshot systray item bus names for re-probing after reload.
	 * Must happen before "exit" signal since systray._cleanup() clears
	 * the Lua-side item tables. The C array is still intact here. */
	{
		systray_item_array_t *items = systray_get_items();
		num_systray = items->len;
		if (num_systray > 0) {
			systray_snaps = calloc(num_systray, sizeof(systray_snapshot_t));
			if (systray_snaps) {
				for (i = 0; i < num_systray; i++) {
					systray_item_t *item = items->tab[i];
					if (item->bus_name)
						systray_snaps[i].bus_name = strdup(item->bus_name);
					if (item->object_path)
						systray_snaps[i].object_path = strdup(item->object_path);
				}
				fprintf(stderr, "somewm: hot-reload: snapshotted %d systray items\n",
					num_systray);
			} else {
				num_systray = 0;
			}
		}
	}

	/* Emit "exit" so Lua code can clean up. This is the teardown contract a
	 * module owning GDBus state has to meet: release your bus names, object
	 * registrations, name watches and signal subscriptions here, and never
	 * close the shared session connection. GLib caches that connection in a
	 * GWeakRef cleared only on finalize, so closing it takes D-Bus away from
	 * the whole process. See lua/naughty/dbus.lua, lua/awful/systray.lua and
	 * lua/awful/statusnotifierwatcher.lua for the three implementations. */
	lua_pushboolean(L, true);
	luaA_signal_emit(L, "exit", 1);

	/* Give the releases "exit" just performed a turn of the loop to land.
	 * GDBus defers the work behind bus_unown_name, unregister_object,
	 * signal_unsubscribe and bus_unwatch_name to the thread-default main
	 * context, so without this every callback they hold is still registered
	 * when the sweep below runs, and the sweep then destroys the very idles
	 * that would have freed them. Measured on the bundled config: 18 lgi
	 * closures still alive at teardown without it, 16 with it, and the ones
	 * it releases are the D-Bus registrations that would otherwise cost
	 * another set on every reload.
	 *
	 * Bounded because a source that is always ready (the Wayland fd under
	 * load) would otherwise spin here. Three iterations is what a released
	 * teardown actually takes. */
	{
		int spins = 0;
		while (g_main_context_pending(NULL) && spins++ < 200)
			g_main_context_iteration(NULL, FALSE);
	}

	luaA_state_teardown_lua(L, true);

	/* Screen indices resolve the client snapshots below. */
	{
		/* 64 is far beyond any real multi-monitor setup */
		screen_t *screen_ptrs[64];
		num_screens = 64;
		luaA_screen_get_all(L, screen_ptrs, &num_screens);
		if (num_screens == 64)
			warn("screen snapshot full at 64, extra screens dropped");

		if (num_screens > 0) {
			screen_snaps = calloc(num_screens, sizeof(screen_snapshot_t));
			if (!screen_snaps) {
				fprintf(stderr, "somewm: hot-reload: failed to allocate screen snapshots\n");
				num_screens = 0;
				goto fail;
			}
		}

		for (i = 0; i < num_screens; i++) {
			screen_t *s = screen_ptrs[i];
			screen_snaps[i].node = s->node;
			screen_snaps[i].monitor = s->monitor;
			screen_snaps[i].index = s->index;
			screen_snaps[i].geometry = s->geometry;
			screen_snaps[i].workarea = s->workarea;
			screen_snaps[i].name = s->name;
			screen_snaps[i].lifecycle = s->lifecycle;
			/* NULL name in old userdata so screen_wipe doesn't free it */
			s->name = NULL;
		}
	}

	/* ================================================================
	 * Phase B2: Snapshot and detach clients
	 * ================================================================ */

	/* Borrow hooks follow node owners through the snapshots and restored clients. */
	declare_hot_reload();
	foreach(drawin, globalconf.drawins)
		widget_nodes_clear(&(*drawin)->widgets);

	if (!clients_detach(&client_snaps, &num_clients, &num_client_snaps)) {
		fprintf(stderr, "somewm: hot-reload: failed to allocate client snapshots\n");
		goto fail;
	}

	/* ================================================================
	 * Phase B3: Snapshot tags
	 * ================================================================ */

	num_tags = globalconf.tags.len;
	if (num_tags > 0) {
		tag_snaps = calloc(num_tags, sizeof(tag_snapshot_t));
		if (!tag_snaps) {
			fprintf(stderr, "somewm: hot-reload: failed to allocate tag snapshots\n");
			num_tags = 0;
			goto fail;
		}
	}

	for (i = 0; i < num_tags; i++) {
		tag_t *t = globalconf.tags.tab[i];

		/* Transfer name ownership to snapshot so tag_wipe doesn't free it.
		 * Tags are recreated from rc.lua defaults, not restored from snapshots. */
		tag_snaps[i].name = t->name;
		t->name = NULL;

		/* Recreated tags get new client arrays. tag_wipe must not visit old clients. */
		t->clients.tab = NULL;
		t->clients.len = t->clients.size = 0;
	}

	/* ================================================================
	 * Phase C: Close old Lua state
	 * ================================================================ */

	/* Screen nodes keep client sibling order while their userdata is replaced. */
	for (i = 0; i < num_screens; i++) {
		screen_t *screen = screen_snaps[i].node->owner;
		screen->node = NULL;
		screen_snaps[i].node->owner = NULL;
	}
	luaA_state_drop_object_pointers();

	luaA_state_teardown_c(L, "hot-reload", true);

	/* Close the old state. Everything that pointed into its userdata has
	 * been detached, snapshotted or NULLed by now.
	 *
	 * Collect first. The teardown and "exit" dropped a great many objects,
	 * and a full pass runs their finalizers while the state is still whole,
	 * which is what lets lgi free the closures they owned. GC has been
	 * stopped since the top of this function precisely so nothing was
	 * collected while C still held pointers; that is over. */
	lua_gc(L, LUA_GCCOLLECT, 0);

	globalconf_L = NULL;
	globalconf.L = NULL;
	lua_close(L);
	L = NULL;

	/* Census. Nothing has created a closure in the new generation yet, so
	 * every closure still alive here belongs to a state that is gone. lgi
	 * only hands a Lua-side owner to call-scoped closures (lgi/callable.c),
	 * so close cannot have freed one that C still holds: what survives is a
	 * callback some module registered and never released on "exit". The
	 * source sweep's half of the same report is in
	 * luaA_cleanup_stale_glib_sources(). */
	{
		int (*live)(int) = dlsym(RTLD_DEFAULT, "lgi_guard_live_count");

		if (!live) {
			fprintf(stderr, "somewm: hot-reload: closure census "
				"unavailable, lgi_closure_guard.so not preloaded\n");
		} else {
			int outstanding = live(-1);

			if (outstanding > 0)
				fprintf(stderr, "somewm: hot-reload: WARNING: %d "
					"lgi callback(s) outlived the state they "
					"were created in; a module did not release "
					"what it registered on \"exit\"\n",
					outstanding);
		}
	}

	globalconf.dpms_ignore_activity = false;

	fprintf(stderr, "somewm: hot-reload: closed old Lua state, creating fresh state\n");

	/* ================================================================
	 * Phase D: Create fresh Lua state
	 * ================================================================ */

	L = luaA_create_fresh_state();
	if (!L) {
		fprintf(stderr, "somewm: hot-reload: FATAL: failed to create fresh Lua state\n");
		goto fail;
	}

	/* Any events queued between the pre-state-swap reset and now would
	 * carry registry refs into the old (leaked) state. Draining them
	 * against the new state would index unrelated slots. In practice
	 * nothing should queue here (wlroots listeners and GLib sources were
	 * dropped earlier), but if something does, drop the stale events
	 * loudly instead of silently corrupting the new state. */
	if (some_event_queue_pending()) {
		warn("hot-reload: events queued during state swap; "
		     "discarding stale refs");
		some_event_queue_reset(NULL);
	}

	/* ================================================================
	 * Phase E: Re-create client objects in new Lua state
	 * ================================================================
	 * We do NOT recreate screens or tags here. The normal startup flow
	 * (screen scanning + rc.lua) creates them. We only recreate clients
	 * because they own wlroots listeners that must be attached to valid
	 * Lua userdata. After rc.lua creates tags, we reassign clients.
	 */

	clients_restore(L, client_snaps, num_clients, num_client_snaps);

	/* ================================================================
	 * Phase F: Reload config
	 * ================================================================
	 * Signal ordering relies on the ::connected pattern (luaclass.c):
	 * when rc.lua connects a handler for request::desktop_decoration,
	 * the C class system auto-emits ::connected, which triggers
	 * awful.screen to call the handler for ALL existing screens.
	 *
	 * 1. Set awesome._restart = true
	 * 2. Create screens from snapshots (must exist before rc.lua)
	 * 3. luaA_loadrc() - ::connected fires handlers for existing screens
	 * 4. screen_emit_scanned() - sets flag, DPI handler runs
	 * 5. client_emit_scanning() - keybinding/mouse/rules setup
	 * 6. Per-client: set screen, emit property + request::manage
	 * 7. client_emit_scanned(), startup, some_refresh()
	 *
	 * No screen_emit_scanning() or luaA_screen_emit_all_added() needed.
	 */

	/* Set awesome._restart = true BEFORE loading rc.lua */
	lua_getglobal(L, "awesome");
	if (lua_istable(L, -1)) {
		lua_pushboolean(L, 1);
		lua_setfield(L, -2, "_restart");

		/* Set awesome._systray_snapshot for Lua-side re-probing */
		if (num_systray > 0 && systray_snaps) {
			lua_newtable(L);
			for (i = 0; i < num_systray; i++) {
				if (systray_snaps[i].bus_name) {
					lua_newtable(L);
					lua_pushstring(L, systray_snaps[i].bus_name);
					lua_setfield(L, -2, "bus_name");
					lua_pushstring(L, systray_snaps[i].object_path
						? systray_snaps[i].object_path
						: "/StatusNotifierItem");
					lua_setfield(L, -2, "object_path");
					lua_rawseti(L, -2, i + 1);
				}
			}
			lua_setfield(L, -2, "_systray_snapshot");
		}
	}
	lua_pop(L, 1);

	/* Recreate screen objects from snapshots BEFORE screen scanning signals.
	 * Screens must exist when rc.lua loads because awful.screen, awful.tag,
	 * naughty etc. all need screens during initialization. */
	for (i = 0; i < num_screens; i++) {
		screen_snapshot_t *ss = &screen_snaps[i];
		screen_t *screen = luaA_screen_new(L, ss->monitor, ss->index);
		if (screen) {
			node_destroy(screen->node);
			screen->node = ss->node;
			screen->node->owner = screen;
			screen->geometry = ss->geometry;
			screen->workarea = ss->workarea;
			screen->lifecycle = ss->lifecycle;
			if (ss->name) {
				screen->name = ss->name;
				ss->name = NULL;  /* Transferred ownership */
			}
		}
		lua_pop(L, 1);  /* luaA_screen_new leaves screen on stack */
	}

	/* Outputs are independent of screens (disabled monitors still have
	 * outputs). Must exist before rc.lua so added::connected works. */
	luaA_output_hot_reload(L);

	/* Load and execute rc.lua.
	 * Screens already exist (created above). When rc.lua registers handlers
	 * for request::desktop_decoration etc., the ::connected pattern
	 * (luaclass.c:308-332) auto-fires them for all existing screens.
	 * This is the same mechanism initial startup uses - no scanning or
	 * _added signals needed. */
	luaA_loadrc();

	/* If the reloaded config hung, luaA_loadrc() aborted it, closed this
	 * state and built another one (rebuilding screens, outputs and clients
	 * on the way). Everything below would otherwise run against the closed
	 * state.
	 *
	 * Known corner: if the hung config called client:swap() before
	 * hanging, the abort's restore keeps that order, so the index pairing
	 * of client_snaps against globalconf.clients below is off by the
	 * swap. Tolerated: the screen loop skips clients the abort already
	 * assigned, so at worst the was_mapped filter mispairs and a signal
	 * burst targets the wrong client. */
	if (globalconf_get_lua_State() != L) {
		fprintf(stderr, "somewm: hot-reload: config timed out, continuing "
			"against the state its abort rebuilt\n");
		L = globalconf_get_lua_State();
	}

	/* Emit scanned so awful.screen knows screen discovery is done */
	screen_emit_scanned();

	/* Client scanning: triggers awful.mouse/keyboard/rules setup */
	client_emit_scanning();

	/* globalconf.clients stores tiling order. Rule callbacks can reorder it
	 * with client:swap(), so restore it after request::manage. */
	client_t **saved_order = NULL;
	if (num_clients > 0) {
		saved_order = malloc(num_clients * sizeof(client_t *));
		if (saved_order)
			memcpy(saved_order, globalconf.clients.tab,
				num_clients * sizeof(client_t *));
	}

	/* Two passes are required: Phase E nulled c->screen for every
	 * client. If a transient is iterated before its parent, the
	 * transient's request::manage signal chain hits permissions.tag,
	 * which dereferences c.transient_for.screen.* on a still-NULL
	 * parent screen. Assign all screens first, then emit signals. */
	for (i = 0; i < num_clients; i++) {
		client_t *c = globalconf.clients.tab[i];

		if (!client_snaps[i].was_mapped)
			continue;

		if (!c->screen && globalconf.screens.len > 0) {
			int si = client_snaps[i].screen_index;
			if (si >= 0 && si < globalconf.screens.len)
				c->screen = globalconf.screens.tab[si];
			else
				c->screen = globalconf.screens.tab[0];
		}
		client_node_attach(c, c->mon);
		if (c->screen && client_snaps[i].num_tag_names > 0) {
			luaA_object_push(L, c->screen);
			lua_getfield(L, -1, "tags");
			int count = luaA_rawlen(L, -1);

			/* screen.tags is in index order. Each duplicate name claims one tag. */
			for (int j = 0; j < client_snaps[i].num_tag_names; j++) {
				for (int k = 1; k <= count; k++) {
					lua_rawgeti(L, -1, k);
					tag_t *t = luaA_checkudata(L, -1, &tag_class);
					if (t->screen == c->screen && t->name
							&& !strcmp(t->name, client_snaps[i].tag_names[j])
							&& !is_client_tagged(c, t)) {
						tag_client(L, c);
						break;
					}
					lua_pop(L, 1);
				}
			}
			lua_pop(L, 2);
		}
	}

	for (i = 0; i < num_clients; i++) {
		client_t *c = globalconf.clients.tab[i];

		if (!client_snaps[i].was_mapped)
			continue;

		luaA_object_push(L, c);

		/* Emit property signals (queued for frame boundary) */
		some_event_queue_signal0(L, -1, SIG_PROPERTY_X);
		some_event_queue_signal0(L, -1, SIG_PROPERTY_Y);
		some_event_queue_signal0(L, -1, SIG_PROPERTY_WIDTH);
		some_event_queue_signal0(L, -1, SIG_PROPERTY_HEIGHT);
		some_event_queue_signal0(L, -1, SIG_PROPERTY_GEOMETRY);
		luaA_object_emit_signal(L, -1, "property::name", 0);
		luaA_object_emit_signal(L, -1, "property::type", 0);
		luaA_object_emit_signal(L, -1, "property::screen", 0);

		/* Emit request::manage so awful.rules applies tags etc. */
		lua_pushliteral(L, "restart");
		lua_newtable(L);
		luaA_object_emit_signal(L, -3, "request::manage", 2);

		lua_pop(L, 1);
	}

	/* Restore pre-reload client order. The manage loop may have
	 * reordered via to_secondary_section()/swap(), but clients
	 * should keep their original tiling positions across reload. */
	if (saved_order && globalconf.clients.len == num_clients) {
		memcpy(globalconf.clients.tab, saved_order,
			num_clients * sizeof(client_t *));
	}
	free(saved_order);

	/* Re-create layer surface objects from the C structs the reload left
	 * alone. After rc.lua, so a request::manage handler exists, and after the
	 * client loop, so screens are assigned. */
	layer_surface_hot_reload(L);

	client_emit_scanned();

	/* Emit startup signal */
	luaA_signal_emit(L, "startup", 0);

	/* Flush visual state */
	some_refresh();

	/* Re-emit cached compositor readiness signals for the new Lua VM.
	 * The original emission sites (run() in somewm.c, xwaylandready() in
	 * xwayland.c) only run once per process; without this mirror, rc.lua
	 * subscribers added on hot-reload would never see them and stall. */
	if (globalconf.somewm_ready_seen)
		luaA_emit_signal_global("somewm::ready");
	if (globalconf.xwayland_ready_seen)
		luaA_emit_signal_global("xwayland::ready");

	globalconf.hot_reload_in_progress = false;

	fprintf(stderr, "somewm: hot-reload: complete (%d clients, %d screens, %d tags reset)\n",
		num_clients, num_screens, num_tags);

	/* Mark new Lgi closures as ready - allows guard to dispatch them.
	 * Must be called AFTER rc.lua is fully loaded and Lgi is stable. */
	luaA_lgi_guard_mark_ready();

	goto cleanup;

fail:
	/* Every one of these is reached with "exit" already emitted and the old
	 * state already gutted, so there is nothing to carry on with. What
	 * matters is not leaving the compositor in a shape no other code
	 * expects: the in-progress flag would refuse every later restart, and a
	 * generation left unmarked makes the guard drop every lgi callback for
	 * the rest of the process. */
	fprintf(stderr, "somewm: hot-reload: FATAL: aborting a half-finished "
		"reload, quitting\n");
	globalconf.hot_reload_in_progress = false;
	luaA_lgi_guard_mark_ready();
	some_compositor_quit();

cleanup:
	/* Free snapshot arrays */
	if (tag_snaps)
		for (i = 0; i < num_tags; i++)
			free(tag_snaps[i].name);
	if (screen_snaps)
		for (i = 0; i < num_screens; i++)
			free(screen_snaps[i].name);
	if (systray_snaps)
		for (i = 0; i < num_systray; i++) {
			free(systray_snaps[i].bus_name);
			free(systray_snaps[i].object_path);
		}
	client_snapshots_free(client_snaps, num_client_snaps);
	free(screen_snaps);
	free(tag_snaps);
	free(systray_snaps);
}

void
luaA_cleanup(void)
{
	if (globalconf_L) {
        declare_state_clear();
		/* Clean up the signal system first */
		luaA_signal_cleanup();

		/* Clean up lock/idle state before closing Lua */
		luaA_awesome_clear_all_idle_timeouts(globalconf_L);
		lua_idle_inhibited = false;
		some_recompute_idle_inhibit();
		globalconf.dpms_ignore_activity = false;
		luaA_awesome_clear_lock_surface(globalconf_L);
		luaA_awesome_clear_lock_covers(globalconf_L);

		/* Close Lua state - this triggers Lua GC which calls registered
		 * collector functions (client_wipe, tag_wipe, screen_wipe, drawin_wipe)
		 * to properly free all Lua objects. This must happen BEFORE
		 * globalconf_wipe() to avoid use-after-free bugs. */
		lua_close(globalconf_L);
		globalconf_L = NULL;

		/* Clean up globalconf structure AFTER closing Lua.
		 * At this point, Lua GC has already destroyed all objects via collectors,
		 * so we're just wiping the (now empty) array pointers. */
		globalconf_wipe();
	}
}

/** Initialize the global configuration structure.
 * This is called early in luaA_init() before any other subsystems.
 *
 * \param L The Lua state to use
 */
void
globalconf_init(lua_State *L)
{
	/* Set the Lua state */
	globalconf.L = L;

	/* Initialize arrays to empty state */
	client_array_init(&globalconf.clients);
	tag_array_init(&globalconf.tags);
	key_array_init(&globalconf.keys);
	button_array_init(&globalconf.buttons);
	screen_array_init(&globalconf.screens);
	drawin_array_init(&globalconf.drawins);
	layer_surface_array_init(&globalconf.layer_surfaces);

	/* Initialize focus state */
	globalconf.focus.client = NULL;
	globalconf.focus.need_update = false;

	/* Initialize screen state */
	globalconf.primary_screen = NULL;

	/* Initialize flags */

	/* Initialize grabbers */
	globalconf.keygrabber = LUA_REFNIL;
	globalconf.mousegrabber = LUA_REFNIL;

	/* Initialize exit code */
	globalconf.exit_code = 0;

	/* Initialize icon size preference */
	globalconf.preferred_icon_size = 0;  /* 0 = no preference */

	/* Initialize X11 stubs */
	globalconf.connection = NULL;
	globalconf.timestamp = 0;
}

/** Cleanup the global configuration structure.
 * This is called at shutdown to free all allocated resources.
 */
void
globalconf_wipe(void)
{
	/* Note: Individual objects are cleaned up by their respective subsystems.
	 * We just need to wipe the arrays themselves, not the objects they contain.
	 */

	/* Wipe arrays - uses DO_NOTHING dtor so it doesn't free the objects */
	client_array_wipe(&globalconf.clients);
	tag_array_wipe(&globalconf.tags);
	screen_array_wipe(&globalconf.screens);
	drawin_array_wipe(&globalconf.drawins);

	/* Clean up input rules */
	input_rules_free();

	/* Clean up wallpaper resources */
	if (globalconf.wallpaper) {
		cairo_surface_destroy(globalconf.wallpaper);
		globalconf.wallpaper = NULL;
	}

	luaA_load_report_wipe();

	/* Zero out the structure */
	memset(&globalconf, 0, sizeof(globalconf));
}

/** Default __index metamethod.
 * Matches AwesomeWM luaa.c:1342-1346.
 * \param L The Lua VM state.
 * \return Number of values pushed.
 */
int
luaA_default_index(lua_State *L)
{
	return luaA_class_index_miss_property(L, NULL);
}

/** Default __newindex metamethod.
 * Matches AwesomeWM luaa.c:1348-1352.
 * \param L The Lua VM state.
 * \return Number of values pushed.
 */
int
luaA_default_newindex(lua_State *L)
{
	return luaA_class_newindex_miss_property(L, NULL);
}
