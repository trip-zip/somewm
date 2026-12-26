#include "client_commands.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

static const struct client_group_info groups[] = {
	{
		.name = "tag",
		.summary = "Switch, list, and configure tags",
	},
	{
		.name = "client",
		.summary = "Manage windows, geometry, properties, and stacking",
	},
	{
		.name = "layout",
		.summary = "Inspect and switch tag layouts",
	},
	{
		.name = "screen",
		.summary = "List, focus, and scale screens",
	},
	{
		.name = "mouse",
		.summary = "Query or move the pointer",
	},
	{
		.name = "mousegrabber",
		.summary = "Inspect and test the mousegrabber",
	},
	{
		.name = "keybind",
		.summary = "List, add, remove, and trigger keybindings",
	},
	{
		.name = "rule",
		.summary = "Inspect and manage client rules",
	},
	{
		.name = "wibar",
		.summary = "Show, hide, toggle, or list wibars",
	},
	{
		.name = "titlebar",
		.summary = "Show, hide, or toggle client titlebars",
	},
	{
		.name = "theme",
		.summary = "Get or set theme values",
	},
	{
		.name = "wallpaper",
		.summary = "Set image or solid-color wallpapers",
	},
	{
		.name = "screenshot",
		.summary = "Capture desktop, screen, client, or region",
	},
	{
		.name = "output",
		.summary = "List outputs",
	},
	{
		.name = "clay",
		.summary = "Inspect the solved Clay layout tree",
	},
	{
		.name = "test",
		.summary = "Run and control nested test compositors",
		.description = "Spawn and manage sandboxed nested somewm compositors for safe rc.lua testing.",
		.footer = "Default --name is 'test'. State lives at $XDG_RUNTIME_DIR/somewm-test/<name>/.\n",
	},
};

static const size_t groups_count = sizeof(groups) / sizeof(groups[0]);

static const struct client_cmd_info standalone_cmds[] = {
	{
		.name = "ping",
		.summary = "Test IPC connection",
	},
	{
		.name = "exec",
		.args = "<command...>",
		.summary = "Spawn a process",
		.details =
			"Runs the remaining arguments through awful.spawn.with_shell().\n"
			"Flags after the command name (for example, 'exec ls --help') are\n"
			"forwarded to the spawned process.\n",
		.payload_after_first = 1,
	},
	{
		.name = "eval",
		.args = "<lua_code>",
		.summary = "Evaluate Lua code in the compositor",
		.details =
			"Compiles and runs the given Lua chunk inside the running compositor.\n"
			"Returns formatted return values or an error.\n\n"
			"Examples:\n"
			"  somewm-client eval 'return awesome.version'\n"
			"  somewm-client eval 'return mouse.coords()'\n",
		.payload_after_first = 1,
	},
	{
		.name = "input",
		.args = "[setting] [value]",
		.summary = "Get or set libinput and keyboard settings",
		.details =
			"Omit arguments to list all settings with current values.\n"
			"Pass a setting name to read it, or a setting and value to update it.\n\n"
			"Pointer settings:\n"
			"  tap_to_click, tap_and_drag, drag_lock, tap_3fg_drag,\n"
			"  natural_scrolling, disable_while_typing, left_handed,\n"
			"  middle_button_emulation, scroll_method, click_method,\n"
			"  send_events_mode, accel_profile, accel_speed, tap_button_map\n\n"
			"Keyboard settings:\n"
			"  keyboard_repeat_rate, keyboard_repeat_delay, xkb_layout,\n"
			"  xkb_variant, xkb_options, xkb_model, xkb_rules\n",
	},
	{
		.name = "dpms",
		.args = "<on|off|status>",
		.summary = "Control display power",
		.arg_completions = "on off status",
	},
	{
		.name = "idle",
		.args = "<timeout|status|clear>",
		.summary = "Manage idle timeouts",
		.details =
			"Actions:\n"
			"  status                   List active idle timeouts\n"
			"  timeout <name> <secs>    Set a named idle timeout (default action: dpms off)\n"
			"  clear [name]             Clear one timeout or all timeouts\n",
		.arg_completions = "timeout status clear",
	},
	{
		.name = "notify",
		.args = "<message> [--title T] [--timeout N] [--urgency U]",
		.summary = "Send a desktop notification",
		.details =
			"Options:\n"
			"  --title <text>              Notification title\n"
			"  --timeout <seconds>         Expiration timeout (default: 5)\n"
			"  --urgency <low|normal|critical>\n"
			"                              Notification urgency preset (default: normal)\n",
		.payload_after_first = 1,
	},
	{
		.name = "version",
		.summary = "Show compositor version",
	},
	{
		.name = "reload",
		.summary = "Hot-reload configuration",
	},
	{
		.name = "restart",
		.summary = "Cold-restart compositor (via somewm-session)",
	},
	{
		.name = "rebuild",
		.summary = "Rebuild and restart (via somewm-session)",
	},
	{
		.name = "lock",
		.summary = "Lock the session",
	},
	{
		.name = "quit",
		.summary = "Exit the compositor",
	},
	{
		.name = "hotkeys",
		.summary = "Show hotkeys popup",
	},
	{
		.name = "menubar",
		.summary = "Show menubar launcher",
	},
	{
		.name = "launcher",
		.summary = "Alias for menubar",
	},
	{
		.name = "commands",
		.summary = "List all registered IPC command names",
	},
	{
		.name = "help",
		.args = "[group] [command]",
		.summary = "Show help for a command group or command",
		.details =
			"Use 'somewm-client help --all' for the full flat command reference.\n"
			"For commands registered by rc.lua, help queries the running compositor.\n",
	},
	{
		.name = "subscribe",
		.args = "[event_types...]",
		.summary = "Stream compositor events until interrupted",
		.details =
			"Can also be invoked as 'somewm-client --subscribe [event_types...]'.\n"
			"Subscription stays open until interrupted or the compositor exits.\n\n"
			"Known event types:\n"
			"  client_manage, client_unmanage, client_focus, client_unfocus,\n"
			"  client_title, client_urgent, client_fullscreen, client_floating,\n"
			"  client_minimized, tag_switch, screen_add, screen_remove, all\n",
	},
};

static const size_t standalone_count =
	sizeof(standalone_cmds) / sizeof(standalone_cmds[0]);

static const struct client_cmd_info subcommands[] = {
	/* tag */
	{
		.group = "tag",
		.name = "view",
		.args = "<N>",
		.summary = "Switch to tag N",
		.details =
			"Arguments:\n"
			"  <N>   1-based tag index on the focused screen\n",
	},
	{
		.group = "tag",
		.name = "toggle",
		.args = "<N>",
		.summary = "Toggle tag N visibility",
	},
	{
		.group = "tag",
		.name = "current",
		.summary = "Get current active tag(s)",
	},
	{
		.group = "tag",
		.name = "list",
		.summary = "List all tags on the focused screen",
	},
	{
		.group = "tag",
		.name = "add",
		.args = "<name> [screen]",
		.summary = "Create a new tag",
	},
	{
		.group = "tag",
		.name = "delete",
		.args = "<name|N>",
		.summary = "Delete a tag",
	},
	{
		.group = "tag",
		.name = "rename",
		.args = "<old> <new>",
		.summary = "Rename a tag",
	},
	{
		.group = "tag",
		.name = "screen",
		.args = "<name|N> [screen]",
		.summary = "Get or move tag to screen",
	},
	{
		.group = "tag",
		.name = "swap",
		.args = "<tag1> <tag2>",
		.summary = "Swap two tags",
	},
	{
		.group = "tag",
		.name = "layout",
		.args = "<name|N> [layout]",
		.summary = "Get or set tag layout",
		.details =
			"Arguments:\n"
			"  <name|N>   Tag name or 1-based index on the focused screen\n"
			"  [layout]   Layout name (omit to print current layout)\n\n"
			"Examples:\n"
			"  somewm-client tag layout 1\n"
			"  somewm-client tag layout 1 tile\n",
	},
	{
		.group = "tag",
		.name = "gap",
		.args = "<name|N> [pixels]",
		.summary = "Get or set tag gap",
	},
	{
		.group = "tag",
		.name = "mwfact",
		.args = "<name|N> [factor]",
		.summary = "Get or set master width factor",
		.details =
			"Arguments:\n"
			"  <name|N>   Tag name or 1-based index on the focused screen\n"
			"  [factor]   Number strictly between 0 and 1 (omit to print current value)\n",
	},

	/* client - Management */
	{
		.group = "client",
		.name = "list",
		.section = "Management",
		.summary = "List all clients",
	},
	{
		.group = "client",
		.name = "kill",
		.section = "Management",
		.args = "<ID|focused> [--force]",
		.summary = "Kill a client",
		.details =
			"Options:\n"
			"  --force   Send SIGKILL to the client PID\n",
	},
	{
		.group = "client",
		.name = "close",
		.section = "Management",
		.args = "<ID|focused>",
		.summary = "Close a client gracefully",
	},
	{
		.group = "client",
		.name = "focus",
		.section = "Management",
		.args = "<ID|next|prev|up|down|left|right>",
		.summary = "Focus a client",
	},
	{
		.group = "client",
		.name = "movetotag",
		.section = "Management",
		.args = "<N> [ID]",
		.summary = "Move client to tag N",
	},
	{
		.group = "client",
		.name = "toggletag",
		.section = "Management",
		.args = "<N> [ID]",
		.summary = "Toggle tag N on client",
	},
	{
		.group = "client",
		.name = "movetoscreen",
		.section = "Management",
		.args = "<screen> [ID]",
		.summary = "Move client to screen",
	},

	/* client - Geometry */
	{
		.group = "client",
		.name = "geometry",
		.section = "Geometry",
		.args = "<ID> [x y w h]",
		.summary = "Get or set client geometry",
	},
	{
		.group = "client",
		.name = "move",
		.section = "Geometry",
		.args = "<ID> <x> <y>",
		.summary = "Move client to position",
	},
	{
		.group = "client",
		.name = "resize",
		.section = "Geometry",
		.args = "<ID> <w> <h>",
		.summary = "Resize client",
	},
	{
		.group = "client",
		.name = "moveresize",
		.section = "Geometry",
		.args = "<ID> <dx> <dy> <dw> <dh>",
		.summary = "Move and resize relatively",
	},
	{
		.group = "client",
		.name = "center",
		.section = "Geometry",
		.args = "<ID|focused>",
		.summary = "Center client on screen",
	},
	{
		.group = "client",
		.name = "placement",
		.section = "Geometry",
		.args = "<func> [ID]",
		.summary = "Apply placement function",
		.details =
			"Available functions:\n"
			"  no_offscreen, no_overlap, under_mouse, next_to_mouse,\n"
			"  maximize, stretch, centered, top_left, top_right,\n"
			"  bottom_left, bottom_right\n",
	},

	/* client - Properties */
	{
		.group = "client",
		.name = "floating",
		.section = "Properties",
		.args = "<ID> [bool]",
		.summary = "Get or set floating state",
	},
	{
		.group = "client",
		.name = "fullscreen",
		.section = "Properties",
		.args = "<ID> [bool]",
		.summary = "Get or set fullscreen state",
	},
	{
		.group = "client",
		.name = "sticky",
		.section = "Properties",
		.args = "<ID> [bool]",
		.summary = "Get or set sticky state",
	},
	{
		.group = "client",
		.name = "ontop",
		.section = "Properties",
		.args = "<ID> [bool]",
		.summary = "Get or set ontop state",
	},
	{
		.group = "client",
		.name = "minimized",
		.section = "Properties",
		.args = "<ID> [bool]",
		.summary = "Get or set minimized state",
	},
	{
		.group = "client",
		.name = "maximized",
		.section = "Properties",
		.args = "<ID> [bool]",
		.summary = "Get or set maximized state",
	},
	{
		.group = "client",
		.name = "maximized_horizontal",
		.section = "Properties",
		.args = "<ID> [bool]",
		.summary = "Get or set horizontal maximized state",
	},
	{
		.group = "client",
		.name = "maximized_vertical",
		.section = "Properties",
		.args = "<ID> [bool]",
		.summary = "Get or set vertical maximized state",
	},
	{
		.group = "client",
		.name = "hidden",
		.section = "Properties",
		.args = "<ID> [bool]",
		.summary = "Get or set hidden state",
	},
	{
		.group = "client",
		.name = "modal",
		.section = "Properties",
		.args = "<ID> [bool]",
		.summary = "Get or set modal state",
	},
	{
		.group = "client",
		.name = "focusable",
		.section = "Properties",
		.args = "<ID> [bool]",
		.summary = "Get or set focusable state",
	},
	{
		.group = "client",
		.name = "urgent",
		.section = "Properties",
		.args = "<ID> [bool]",
		.summary = "Get or set urgent state",
	},
	{
		.group = "client",
		.name = "above",
		.section = "Properties",
		.args = "<ID> [bool]",
		.summary = "Get or set above state",
	},
	{
		.group = "client",
		.name = "below",
		.section = "Properties",
		.args = "<ID> [bool]",
		.summary = "Get or set below state",
	},
	{
		.group = "client",
		.name = "skip_taskbar",
		.section = "Properties",
		.args = "<ID> [bool]",
		.summary = "Get or set skip_taskbar state",
	},
	{
		.group = "client",
		.name = "opacity",
		.section = "Properties",
		.args = "<ID> [0.0-1.0]",
		.summary = "Get or set opacity",
	},

	/* client - Stacking */
	{
		.group = "client",
		.name = "raise",
		.section = "Stacking",
		.args = "<ID|focused>",
		.summary = "Raise client to top",
	},
	{
		.group = "client",
		.name = "lower",
		.section = "Stacking",
		.args = "<ID|focused>",
		.summary = "Lower client to bottom",
	},
	{
		.group = "client",
		.name = "swap",
		.section = "Stacking",
		.args = "<ID1> <ID2>",
		.summary = "Swap two clients",
	},
	{
		.group = "client",
		.name = "swapidx",
		.section = "Stacking",
		.args = "<+/-N> [ID]",
		.summary = "Swap with Nth client in stack",
	},
	{
		.group = "client",
		.name = "zoom",
		.section = "Stacking",
		.args = "<ID|focused>",
		.summary = "Swap client with master",
	},

	/* client - Queries */
	{
		.group = "client",
		.name = "visible",
		.section = "Queries",
		.summary = "List visible clients on current tags",
	},
	{
		.group = "client",
		.name = "tiled",
		.section = "Queries",
		.summary = "List tiled clients on focused screen",
	},
	{
		.group = "client",
		.name = "master",
		.section = "Queries",
		.summary = "Get master client on focused screen",
	},
	{
		.group = "client",
		.name = "info",
		.section = "Queries",
		.args = "<ID|focused>",
		.summary = "Get detailed client info",
	},

	/* layout */
	{
		.group = "layout",
		.name = "list",
		.summary = "List available layouts for the current tag",
	},
	{
		.group = "layout",
		.name = "get",
		.summary = "Get current layout name",
	},
	{
		.group = "layout",
		.name = "set",
		.args = "<name|N>",
		.summary = "Set layout by name or index",
	},
	{
		.group = "layout",
		.name = "next",
		.summary = "Cycle to next layout",
	},
	{
		.group = "layout",
		.name = "prev",
		.summary = "Cycle to previous layout",
	},

	/* screen */
	{
		.group = "screen",
		.name = "list",
		.summary = "List all screens",
	},
	{
		.group = "screen",
		.name = "focused",
		.summary = "Get focused screen info",
	},
	{
		.group = "screen",
		.name = "count",
		.summary = "Get number of screens",
	},
	{
		.group = "screen",
		.name = "clients",
		.args = "<ID>",
		.summary = "List clients on a screen",
	},
	{
		.group = "screen",
		.name = "scale",
		.args = "[screen] [value]",
		.summary = "Get or set screen scale",
		.details =
			"Examples:\n"
			"  somewm-client screen scale          Get focused screen scale\n"
			"  somewm-client screen scale 1        Get screen 1 scale\n"
			"  somewm-client screen scale 1.5      Set focused screen scale to 1.5\n"
			"  somewm-client screen scale 1 1.5    Set screen 1 scale to 1.5\n",
	},
	{
		.group = "screen",
		.name = "focus",
		.args = "<id|next|prev>",
		.summary = "Focus a screen",
	},

	/* mouse */
	{
		.group = "mouse",
		.name = "coords",
		.args = "[x y]",
		.summary = "Get or set cursor position",
	},
	{
		.group = "mouse",
		.name = "screen",
		.summary = "Get screen under cursor",
	},

	/* mousegrabber */
	{
		.group = "mousegrabber",
		.name = "isrunning",
		.summary = "Check if mousegrabber is active",
	},
	{
		.group = "mousegrabber",
		.name = "stop",
		.summary = "Stop the active mousegrabber",
	},
	{
		.group = "mousegrabber",
		.name = "test",
		.args = "[max_events]",
		.summary = "Run a mousegrabber event counter test",
	},
	{
		.group = "mousegrabber",
		.name = "track",
		.summary = "Track mouse coordinates until buttons are released",
	},

	/* keybind */
	{
		.group = "keybind",
		.name = "list",
		.args = "[client]",
		.summary = "List global or client keybindings",
	},
	{
		.group = "keybind",
		.name = "add",
		.args = "<mods> <key> <cmd> [desc] [group]",
		.summary = "Add global keybinding",
		.details =
			"Example:\n"
			"  somewm-client keybind add Mod4+Shift t 'kitty' 'spawn terminal' 'launcher'\n",
	},
	{
		.group = "keybind",
		.name = "remove",
		.args = "<mods> <key>",
		.summary = "Remove global keybinding",
	},
	{
		.group = "keybind",
		.name = "trigger",
		.args = "<mods> <key>",
		.summary = "Manually trigger global keybinding",
	},

	/* rule */
	{
		.group = "rule",
		.name = "list",
		.summary = "List all client rules",
	},
	{
		.group = "rule",
		.name = "add",
		.args = "<json>",
		.summary = "Add rule from JSON",
	},
	{
		.group = "rule",
		.name = "remove",
		.args = "<id>",
		.summary = "Remove rule by ID",
	},
	{
		.group = "rule",
		.name = "test",
		.args = "<client_id|focused>",
		.summary = "Show which rules match a client",
	},

	/* wibar */
	{
		.group = "wibar",
		.name = "list",
		.summary = "List all wibars",
	},
	{
		.group = "wibar",
		.name = "show",
		.args = "<screen|all>",
		.summary = "Show wibar(s)",
	},
	{
		.group = "wibar",
		.name = "hide",
		.args = "<screen|all>",
		.summary = "Hide wibar(s)",
	},
	{
		.group = "wibar",
		.name = "toggle",
		.args = "<screen|all>",
		.summary = "Toggle wibar(s)",
	},

	/* titlebar */
	{
		.group = "titlebar",
		.name = "show",
		.args = "[ID] [position]",
		.summary = "Show titlebar",
	},
	{
		.group = "titlebar",
		.name = "hide",
		.args = "[ID] [position]",
		.summary = "Hide titlebar",
	},
	{
		.group = "titlebar",
		.name = "toggle",
		.args = "[ID] [position]",
		.summary = "Toggle titlebar",
	},

	/* theme */
	{
		.group = "theme",
		.name = "get",
		.args = "[key]",
		.summary = "Get theme value(s)",
	},
	{
		.group = "theme",
		.name = "set",
		.args = "<key> <value>",
		.summary = "Set theme value",
	},

	/* wallpaper */
	{
		.group = "wallpaper",
		.name = "set",
		.args = "<path> [screen]",
		.summary = "Set wallpaper from image",
	},
	{
		.group = "wallpaper",
		.name = "fill",
		.args = "<path> [screen]",
		.summary = "Set wallpaper filling screen without borders",
	},
	{
		.group = "wallpaper",
		.name = "color",
		.args = "<hex> [screen]",
		.summary = "Set solid color wallpaper",
	},

	/* screenshot */
	{
		.group = "screenshot",
		.name = "save",
		.args = "<path> [--transparent]",
		.summary = "Save full desktop screenshot",
		.details =
			"Options:\n"
			"  -t, --transparent   Preserve alpha channel (omit wallpaper)\n",
	},
	{
		.group = "screenshot",
		.name = "client",
		.args = "<path> [ID|focused]",
		.summary = "Save client window screenshot",
	},
	{
		.group = "screenshot",
		.name = "screen",
		.args = "<path> [ID]",
		.summary = "Save single screen screenshot",
	},
	{
		.group = "screenshot",
		.name = "interactive",
		.args = "<path>",
		.summary = "Drag-to-select region and save",
	},

	/* output */
	{
		.group = "output",
		.name = "list",
		.summary = "List all outputs",
	},

	/* clay */
	{
		.group = "clay",
		.name = "tree",
		.args = "[screen]",
		.summary = "Dump the solved Clay tree",
	},

	/* test (client-side orchestrator) */
	{
		.group = "test",
		.name = "start",
		.args = "[options]",
		.summary = "Spawn a nested somewm for safe rc.lua testing",
		.details =
			"Options:\n"
			"  -c, --config FILE          Path to rc.lua to load\n"
			"  -n, --name NAME            Instance name (default: test)\n"
			"      --host MODE            wayland, x11, or headless (default: wayland)\n"
			"      --keybinds MODE        auto, inhibit, remap, or none (default: auto)\n"
			"      --no-marker            Disable the nested test marker\n"
			"  -f, --force                Replace an already-running instance\n",
	},
	{
		.group = "test",
		.name = "stop",
		.args = "[--name NAME]",
		.summary = "Stop a nested instance",
		.details =
			"Options:\n"
			"  -n, --name NAME   Instance name (default: test)\n",
	},
	{
		.group = "test",
		.name = "list",
		.args = "[--json]",
		.summary = "List running nested instances",
	},
	{
		.group = "test",
		.name = "run",
		.args = "[--name NAME] -- <cmd> [args...]",
		.summary = "Spawn a process inside the nested instance",
		.details =
			"Options:\n"
			"  -n, --name NAME   Instance name (default: test)\n"
			"Arguments after '--' are passed verbatim to the command.\n",
	},
	{
		.group = "test",
		.name = "eval",
		.args = "[--name NAME] <lua-code>",
		.summary = "Evaluate Lua inside the nested instance",
		.details =
			"Options:\n"
			"  -n, --name NAME   Instance name (default: test)\n",
	},
	{
		.group = "test",
		.name = "reload",
		.args = "[--name NAME]",
		.summary = "Reload config in the nested instance",
		.details =
			"Options:\n"
			"  -n, --name NAME   Instance name (default: test)\n",
	},
	{
		.group = "test",
		.name = "logs",
		.args = "[--name NAME] [-f]",
		.summary = "View or follow the nested instance's log",
		.details =
			"Options:\n"
			"  -n, --name NAME   Instance name (default: test)\n"
			"  -f, --follow      Follow log output\n",
	},
};

static const size_t subcommands_count =
	sizeof(subcommands) / sizeof(subcommands[0]);

const struct client_group_info *
client_find_group(const char *name)
{
	if (!name)
		return NULL;
	for (size_t i = 0; i < groups_count; i++) {
		if (strcmp(groups[i].name, name) == 0)
			return &groups[i];
	}
	return NULL;
}

const struct client_cmd_info *
client_find_standalone(const char *name)
{
	if (!name)
		return NULL;
	for (size_t i = 0; i < standalone_count; i++) {
		if (strcmp(standalone_cmds[i].name, name) == 0)
			return &standalone_cmds[i];
	}
	return NULL;
}

const struct client_cmd_info *
client_find_subcommand(const char *group, const char *name)
{
	if (!group || !name)
		return NULL;
	for (size_t i = 0; i < subcommands_count; i++) {
		if (strcmp(subcommands[i].group, group) == 0 &&
		    strcmp(subcommands[i].name, name) == 0)
			return &subcommands[i];
	}
	return NULL;
}

static void
print_aligned(FILE *out, const char *left, int width, const char *right)
{
	int len = (int)strlen(left);
	if (len > width) {
		fprintf(out, "  %s\n", left);
		fprintf(out, "  %*s  %s\n", width, "", right);
	} else {
		fprintf(out, "  %-*s  %s\n", width, left, right);
	}
}

static void
print_usage_header(FILE *out, const char *progname)
{
	fprintf(out, "Control a running somewm compositor over IPC.\n\n");
	fprintf(out, "Usage:\n");
	fprintf(out, "  %s [OPTIONS] <COMMAND> [ARGS...]\n\n", progname);

	fprintf(out, "Options:\n");
	print_aligned(out, "--json", 22, "Output responses as JSON");
	print_aligned(out, "--subscribe [EVENTS]", 22, "Stream compositor events until interrupted");
	print_aligned(out, "--completions <SHELL>", 22, "Print shell completions (bash, zsh, fish)");
	print_aligned(out, "--help-all", 22, "Show the full command reference");
	print_aligned(out, "-h, --help", 22, "Show help");
	fprintf(out, "\n");
}

void
client_print_top_help(FILE *out, const char *progname)
{
	print_usage_header(out, progname);

	fprintf(out, "Command groups:\n");
	for (size_t i = 0; i < groups_count; i++) {
		print_aligned(out, groups[i].name, 14, groups[i].summary);
	}
	fprintf(out, "\n");

	fprintf(out, "Commands:\n");
	for (size_t i = 0; i < standalone_count; i++) {
		if (strcmp(standalone_cmds[i].name, "subscribe") == 0)
			continue;
		print_aligned(out, standalone_cmds[i].name, 14, standalone_cmds[i].summary);
	}
	fprintf(out, "\n");

	fprintf(out, "Run '%s <command> --help' for subcommands and options.\n", progname);
	fprintf(out, "Run '%s --help-all' for the full command reference.\n", progname);
}

static void
format_cmd_label(char *buf, size_t cap, const char *name, const char *args)
{
	if (args && args[0])
		snprintf(buf, cap, "%s %s", name, args);
	else
		snprintf(buf, cap, "%s", name);
}

void
client_print_group_help(FILE *out, const char *progname,
                        const struct client_group_info *group)
{
	if (!group)
		return;

	fprintf(out, "%s.\n\n", group->description ? group->description : group->summary);
	fprintf(out, "Usage:\n");
	fprintf(out, "  %s %s <SUBCOMMAND> [ARGS...]\n\n", progname, group->name);

	int width = 0;
	char label[128];
	for (size_t i = 0; i < subcommands_count; i++) {
		if (strcmp(subcommands[i].group, group->name) != 0)
			continue;
		format_cmd_label(label, sizeof(label), subcommands[i].name, subcommands[i].args);
		int len = (int)strlen(label);
		if (len > width && len <= 34)
			width = len;
	}
	if (width < 12)
		width = 12;

	const char *current_section = NULL;
	int printed_header = 0;
	for (size_t i = 0; i < subcommands_count; i++) {
		const struct client_cmd_info *cmd = &subcommands[i];
		if (strcmp(cmd->group, group->name) != 0)
			continue;

		if (cmd->section) {
			if (!current_section || strcmp(current_section, cmd->section) != 0) {
				if (current_section)
					fprintf(out, "\n");
				fprintf(out, "%s:\n", cmd->section);
				current_section = cmd->section;
				printed_header = 1;
			}
		} else if (!printed_header) {
			fprintf(out, "Subcommands:\n");
			printed_header = 1;
		}

		format_cmd_label(label, sizeof(label), cmd->name, cmd->args);
		print_aligned(out, label, width, cmd->summary);
	}

	fprintf(out, "\n");
	if (group->footer)
		fprintf(out, "%s\n", group->footer);
	fprintf(out, "Run '%s %s <subcommand> --help' for details.\n", progname, group->name);
}

void
client_print_cmd_help(FILE *out, const char *progname,
                      const struct client_cmd_info *cmd)
{
	if (!cmd)
		return;

	char label[128];
	format_cmd_label(label, sizeof(label), cmd->name, cmd->args);
	fprintf(out, "%s.\n\n", cmd->summary);
	fprintf(out, "Usage:\n");
	if (cmd->group)
		fprintf(out, "  %s %s %s\n", progname, cmd->group, label);
	else
		fprintf(out, "  %s %s\n", progname, label);

	if (cmd->details)
		fprintf(out, "\n%s", cmd->details);
}

void
client_print_all_help(FILE *out, const char *progname)
{
	print_usage_header(out, progname);

	char label[128];
	fprintf(out, "Commands:\n");
	for (size_t i = 0; i < standalone_count; i++) {
		format_cmd_label(label, sizeof(label),
		                 standalone_cmds[i].name, standalone_cmds[i].args);
		print_aligned(out, label, 30, standalone_cmds[i].summary);
	}

	for (size_t g = 0; g < groups_count; g++) {
		fprintf(out, "\n%s (%s):\n", groups[g].name, groups[g].summary);
		for (size_t i = 0; i < subcommands_count; i++) {
			const struct client_cmd_info *cmd = &subcommands[i];
			if (strcmp(cmd->group, groups[g].name) != 0)
				continue;
			if (cmd->args && cmd->args[0])
				snprintf(label, sizeof(label), "%s %s %s",
				         cmd->group, cmd->name, cmd->args);
			else
				snprintf(label, sizeof(label), "%s %s", cmd->group, cmd->name);
			print_aligned(out, label, 36, cmd->summary);
		}
	}
}

static void
print_single_quoted(FILE *out, const char *s)
{
	fputc('\'', out);
	for (const char *p = s; *p; p++) {
		if (*p == '\'')
			fputs("'\\''", out);
		else
			fputc(*p, out);
	}
	fputc('\'', out);
}

static void
print_group_subcmds_spaced(FILE *out, const char *group_name)
{
	int first = 1;
	for (size_t i = 0; i < subcommands_count; i++) {
		if (strcmp(subcommands[i].group, group_name) != 0)
			continue;
		if (!first)
			fputc(' ', out);
		fputs(subcommands[i].name, out);
		first = 0;
	}
}

static void
print_top_names_spaced(FILE *out)
{
	for (size_t i = 0; i < groups_count; i++) {
		if (i > 0)
			fputc(' ', out);
		fputs(groups[i].name, out);
	}
	for (size_t i = 0; i < standalone_count; i++) {
		fputc(' ', out);
		fputs(standalone_cmds[i].name, out);
	}
}

static void
print_bash_completions(void)
{
	printf("_somewm_client() {\n");
	printf("  local cur prev\n");
	printf("  COMPREPLY=()\n");
	printf("  cur=\"${COMP_WORDS[COMP_CWORD]}\"\n");
	printf("  prev=\"${COMP_WORDS[COMP_CWORD-1]}\"\n\n");

	printf("  local top_cmds=\"");
	print_top_names_spaced(stdout);
	printf("\"\n");

	printf("  local opts=\"--json --subscribe --completions --help-all --help -h\"\n\n");

	printf("  if [[ ${COMP_CWORD} -eq 1 ]]; then\n");
	printf("    COMPREPLY=( $(compgen -W \"${top_cmds} ${opts}\" -- \"${cur}\") )\n");
	printf("    return 0\n");
	printf("  fi\n\n");

	printf("  if [[ \"${prev}\" == \"--completions\" ]]; then\n");
	printf("    COMPREPLY=( $(compgen -W \"bash zsh fish\" -- \"${cur}\") )\n");
	printf("    return 0\n");
	printf("  fi\n\n");

	printf("  local cmd_index=1\n");
	printf("  if [[ \"${COMP_WORDS[1]}\" == \"--json\" ]]; then\n");
	printf("    cmd_index=2\n");
	printf("  fi\n\n");

	printf("  if [[ ${COMP_CWORD} -eq ${cmd_index} ]]; then\n");
	printf("    COMPREPLY=( $(compgen -W \"${top_cmds}\" -- \"${cur}\") )\n");
	printf("    return 0\n");
	printf("  fi\n\n");

	printf("  local cmd=\"${COMP_WORDS[cmd_index]}\"\n");
	printf("  if [[ \"${cmd}\" == \"help\" ]]; then\n");
	printf("    if [[ ${COMP_CWORD} -eq $((cmd_index + 1)) ]]; then\n");
	printf("      COMPREPLY=( $(compgen -W \"${top_cmds} --all\" -- \"${cur}\") )\n");
	printf("      return 0\n");
	printf("    fi\n");
	printf("    cmd=\"${COMP_WORDS[cmd_index + 1]}\"\n");
	printf("  fi\n\n");

	printf("  case \"${cmd}\" in\n");
	for (size_t i = 0; i < groups_count; i++) {
		printf("    %s)\n", groups[i].name);
		printf("      COMPREPLY=( $(compgen -W \"");
		print_group_subcmds_spaced(stdout, groups[i].name);
		printf("\" -- \"${cur}\") )\n");
		printf("      ;;\n");
	}
	for (size_t i = 0; i < standalone_count; i++) {
		if (!standalone_cmds[i].arg_completions)
			continue;
		printf("    %s)\n", standalone_cmds[i].name);
		printf("      COMPREPLY=( $(compgen -W \"%s\" -- \"${cur}\") )\n",
		       standalone_cmds[i].arg_completions);
		printf("      ;;\n");
	}
	printf("  esac\n");
	printf("}\n");
	printf("complete -F _somewm_client somewm-client\n");
}

static void
print_zsh_completions(void)
{
	printf("#compdef somewm-client\n\n");
	printf("_somewm_client() {\n");
	printf("  local -a commands\n");
	printf("  commands=(\n");
	for (size_t i = 0; i < groups_count; i++) {
		char entry[256];
		snprintf(entry, sizeof(entry), "%s:%s", groups[i].name, groups[i].summary);
		fputs("    ", stdout);
		print_single_quoted(stdout, entry);
		putchar('\n');
	}
	for (size_t i = 0; i < standalone_count; i++) {
		char entry[256];
		snprintf(entry, sizeof(entry), "%s:%s",
		         standalone_cmds[i].name, standalone_cmds[i].summary);
		fputs("    ", stdout);
		print_single_quoted(stdout, entry);
		putchar('\n');
	}
	printf("  )\n\n");

	printf("  _arguments -C \\\n");
	printf("    '--json[Output responses as JSON]' \\\n");
	printf("    '--subscribe[Stream compositor events]' \\\n");
	printf("    '--completions[Print shell completion script]:shell:(bash zsh fish)' \\\n");
	printf("    '--help-all[Show full command reference]' \\\n");
	printf("    '(-h --help)'{-h,--help}'[Show help]' \\\n");
	printf("    '1:command:->cmd' \\\n");
	printf("    '*::arg:->args'\n\n");

	printf("  case $state in\n");
	printf("    cmd)\n");
	printf("      _describe 'command' commands\n");
	printf("      ;;\n");
	printf("    args)\n");
	printf("      local target=\"${words[1]}\"\n");
	printf("      if [[ \"$target\" == \"help\" ]]; then\n");
	printf("        if (( CURRENT == 2 )); then\n");
	printf("          _describe 'command' commands\n");
	printf("          return\n");
	printf("        fi\n");
	printf("        target=\"${words[2]}\"\n");
	printf("      fi\n");
	printf("      case \"$target\" in\n");
	for (size_t i = 0; i < groups_count; i++) {
		printf("        %s) _values 'subcommand' ", groups[i].name);
		print_group_subcmds_spaced(stdout, groups[i].name);
		printf(" ;;\n");
	}
	for (size_t i = 0; i < standalone_count; i++) {
		if (!standalone_cmds[i].arg_completions)
			continue;
		printf("        %s) _values 'action' %s ;;\n",
		       standalone_cmds[i].name, standalone_cmds[i].arg_completions);
	}
	printf("      esac\n");
	printf("      ;;\n");
	printf("  esac\n");
	printf("}\n\n");
	printf("_somewm_client \"$@\"\n");
}

static void
print_fish_completions(void)
{
	printf("# Fish completions for somewm-client\n\n");
	printf("complete -c somewm-client -f\n");
	printf("complete -c somewm-client -n '__fish_use_subcommand' -l json -d 'Output responses as JSON'\n");
	printf("complete -c somewm-client -n '__fish_use_subcommand' -l subscribe -d 'Stream compositor events'\n");
	printf("complete -c somewm-client -n '__fish_use_subcommand' -l completions -a 'bash zsh fish' -d 'Print shell completion script'\n");
	printf("complete -c somewm-client -n '__fish_use_subcommand' -l help-all -d 'Show full command reference'\n");
	printf("complete -c somewm-client -n '__fish_use_subcommand' -s h -l help -d 'Show help'\n\n");

	printf("# Command groups and standalone commands\n");
	for (size_t i = 0; i < groups_count; i++) {
		printf("complete -c somewm-client -n '__fish_use_subcommand' -a '%s' -d ",
		       groups[i].name);
		print_single_quoted(stdout, groups[i].summary);
		putchar('\n');
	}
	for (size_t i = 0; i < standalone_count; i++) {
		printf("complete -c somewm-client -n '__fish_use_subcommand' -a '%s' -d ",
		       standalone_cmds[i].name);
		print_single_quoted(stdout, standalone_cmds[i].summary);
		putchar('\n');
	}

	printf("\n# Subcommands\n");
	for (size_t i = 0; i < groups_count; i++) {
		printf("complete -c somewm-client -n '__fish_seen_subcommand_from %s' -a '",
		       groups[i].name);
		print_group_subcmds_spaced(stdout, groups[i].name);
		printf("'\n");
	}
	for (size_t i = 0; i < standalone_count; i++) {
		if (!standalone_cmds[i].arg_completions)
			continue;
		printf("complete -c somewm-client -n '__fish_seen_subcommand_from %s' -a '%s'\n",
		       standalone_cmds[i].name, standalone_cmds[i].arg_completions);
	}
	printf("complete -c somewm-client -n '__fish_seen_subcommand_from help' -a '--all ");
	print_top_names_spaced(stdout);
	printf("'\n");
}

int
client_print_completions(const char *shell)
{
	if (strcmp(shell, "bash") == 0) {
		print_bash_completions();
		return 0;
	}
	if (strcmp(shell, "zsh") == 0) {
		print_zsh_completions();
		return 0;
	}
	if (strcmp(shell, "fish") == 0) {
		print_fish_completions();
		return 0;
	}
	fprintf(stderr, "Unknown shell: %s (supported: bash, zsh, fish)\n", shell);
	return 1;
}
