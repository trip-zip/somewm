#include "drawin.h"
#include "drawable.h"
#include "screen.h"
#include "signal.h"
#include "button.h"
#include "luaa.h"
#include "common/lualib.h"
#include "common/luaclass.h"
#include "common/luaobject.h"
#include "../somewm_api.h"
#include "common/util.h"
#include "../globalconf.h"
#include "../shadow.h"
#include "../declare.h"
#include "../event.h"
#include "../widget.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <wlr/types/wlr_output.h>

/* AwesomeWM class system - drawin class */
lua_class_t drawin_class;

/* NOTE: LUA_OBJECT_FUNCS is now in drawin.h, not here */

/* Weak-valued registry mapping drawin_t* -> Lua userdata so hidden/exiting
 * drawins still receive animation::start and animation::end while alive in Lua. */
static const char drawin_weak_key;

static void
drawin_weak_table(lua_State *L)
{
	luaA_registry_weak_table(L, &drawin_weak_key, "v");
}

bool
drawin_push_weak(lua_State *L, drawin_t *d)
{
	if (!d) return false;
	luaA_object_push(L, d);
	if (lua_isuserdata(L, -1)) return true;
	lua_pop(L, 1);
	drawin_weak_table(L);
	lua_pushlightuserdata(L, d);
	lua_rawget(L, -2);
	lua_remove(L, -2);
	if (lua_isuserdata(L, -1)) return true;
	lua_pop(L, 1);
	return false;
}

/* Forward declarations */
static void drawin_set_visible(lua_State *L, int udx, bool v);

/* An ontop bar uses a lower band than a plain ontop wibox. Desktop and
 * splash types take precedence over ontop. Notification type takes
 * precedence over bar placement. */
static enum node_layer
drawin_layer_word(drawin_t *d)
{
	if (session_is_locked() && some_is_lock_drawin(d))
		return some_get_lua_lock_surface() == d ? LAYER_LOCK_SURFACE : LAYER_LOCK_COVER;
	if (d->attachment.kind)
		return d->attachment.kind >= 3 ? LAYER_NOTIFICATION : LAYER_WIBOX_ONTOP;
	if (d->type == WINDOW_TYPE_DESKTOP || d->type == WINDOW_TYPE_SPLASH)
		return LAYER_WIBOX_DESKTOP;
	if (d->ontop) {
		if (d->type == WINDOW_TYPE_NOTIFICATION)
			return LAYER_NOTIFICATION;
		if (d->bar.edge)
			return LAYER_BAR_ONTOP;
		return LAYER_WIBOX_ONTOP;
	}
	return LAYER_WIBOX;
}

void
drawin_update_layer(drawin_t *d)
{
	if (d->node)
		d->node->layer = drawin_layer_word(d);
	declare_mark_all_dirty();
}

/* Forward declarations for workarea updates */


/** Ensure drawable has a surface with correct geometry.
 * Matches AwesomeWM's drawin_update_drawing (drawin.c:194-200).
 * Called when drawin becomes visible to ensure Lua has a surface to draw to.
 * \param L The Lua VM state.
 * \param widx The drawin stack index.
 */
static void
drawin_update_drawing(lua_State *L, int widx)
{
	drawin_t *w = luaA_checkudata(L, widx, &drawin_class);
	luaA_object_push_item(L, widx, w->drawable);
	drawable_set_geometry(L, -1, (area_t) {
		.x = w->x,
		.y = w->y,
		.width = w->width,
		.height = w->height
	}, false);
	lua_pop(L, 1);
}

/** Refresh callback for drawable - called when drawable content should be displayed
 * This updates the scene graph buffer with new Cairo-rendered content
 */

void
drawin_mark_dirty(drawin_t *drawin)
{
	Monitor *m = luaA_monitor_get_by_screen(globalconf_get_lua_State(), drawin->screen);
	if (m && m->declare)
		declare_output_mark_dirty(m->declare);
}

bool
drawin_widget_host(drawin_t *d, struct widget_host *out)
{
	Monitor *m = luaA_monitor_get_by_screen(globalconf_get_lua_State(), d->screen);
	struct node *parent = d->screen && d->screen->node
		? d->screen->node : declare_node_root(NULL);
	if (d->node->parent != parent)
		node_append(parent, d->node);
	if (!m)
		return false;
	*out = (struct widget_host) {
		.role = "drawin",
		.tree = &d->widgets,
		.m = m,
		.drawable = d->drawable,
		.id = (uint32_t)node_handle(d->node),
		.x = d->x - m->m.x, .y = d->y - m->m.y,
		.w = d->width, .h = d->height,
		.src = { DECLARE_SRC_USER, DECLARE_SRC_USER },
		.radius = d->node->words.radius,
		.path_clip = d->shape.ref != LUA_NOREF,
		.visible = d->visible,
	};
	if (d->node->ui_box) {
		const struct node_words *w = &d->node->words;
		out->x = w->position[0] + d->screen->geometry.x - m->m.x;
		out->y = w->position[1] + d->screen->geometry.y - m->m.y;
		if (w->sizing[0] == WIDGET_SIZING_FIXED) out->w = w->size[0];
		if (w->sizing[1] == WIDGET_SIZING_FIXED) out->h = w->size[1];
		out->visible = !d->node->hidden;
	}
	/* A bar's thickness is the theme's; its length the output's when it
	 * stretches, the theme's otherwise. */
	if (d->bar.edge != DRAWIN_EDGE_NONE) {
		bool horizontal = d->bar.edge == DRAWIN_EDGE_TOP || d->bar.edge == DRAWIN_EDGE_BOTTOM;
		out->src[horizontal ? 1 : 0] = DECLARE_SRC_THEME;
		out->src[horizontal ? 0 : 1] = d->bar.stretch ? DECLARE_SRC_OUTPUT : DECLARE_SRC_THEME;
	}
	return true;
}

/** Select a screen from the drawin's plane coordinates. */
static void
drawin_reassign_screen(lua_State *L, drawin_t *drawin, int drawin_idx)
{
	Monitor *m;
	screen_t *new_screen;
	screen_t *old_screen = drawin->screen;

	/* Prefer the Awesome-compatible screen whose geometry contains the
	 * drawin.  A 4K output may be split into fake screens; mapping through the
	 * physical Monitor first would assign the right-half wibar to the left
	 * physical screen and leave fake screen 2 without a top strut. */
	new_screen = luaA_screen_getbycoord(L, drawin->x, drawin->y);

	if (!new_screen) {
		/* Fall back to the physical monitor for layouts with gaps or before
		 * screen geometry has been initialized. */
		m = some_monitor_at((double)drawin->x, (double)drawin->y);
		if (!m)
			m = some_get_focused_monitor();
		new_screen = m ? luaA_screen_get_by_monitor(L, m) : NULL;
	}

	/* If screen changed, update and emit signal */
	if (old_screen != new_screen) {
		drawin->screen = new_screen;
		struct widget_host host;
		drawin_widget_host(drawin, &host);

		/* Emit property::screen signal */
		if (drawin_idx != 0 && !(drawin->node && drawin->node->ui_box)) {
			luaA_awm_object_emit_signal(L, drawin_idx, "property::screen", 0);
		}
	}
}

static void
drawin_assign_screen(lua_State *L, drawin_t *drawin, int drawin_idx)
{
	if (drawin->node && drawin->node->ui_box)
		return;
	drawin_reassign_screen(L, drawin, drawin_idx);
}

/* ========================================================================
 * Drawin object management - AwesomeWM class system
 * ======================================================================== */

/** Allocator for drawin objects (AwesomeWM class system)
 * This is called by luaA_class_setup() when a new drawin is created
 * \param L Lua state
 * \return Pointer to new drawin object
 */
static drawin_t *
drawin_allocator(lua_State *L)
{
	drawin_t *drawin;

	/* Call macro-generated drawin_new() to create and initialize the object
	 * This sets up the userdata, metatable, and basic class infrastructure */
	drawin = drawin_new(L);
	drawin->node = declare_node_create(NULL, NODE_WIBOX, DECLARE_KIND_DRAWIN, drawin);
	drawin->node->words.opacity = -1;

	/* Initialize drawin object with AwesomeWM defaults */
	drawin->x = 0;
	drawin->y = 0;
	drawin->width = 1;
	drawin->height = 1;
	drawin->geometry_dirty = false;
	drawin->visible = false;
	drawin->ontop = false;
	drawin->cursor = strdup("left_ptr");
	drawin->type = WINDOW_TYPE_NORMAL;
	drawin_update_layer(drawin);
	drawin->node->words.border[3] = 1;
	drawin->strut.left = 0;
	drawin->strut.right = 0;
	drawin->strut.top = 0;
	drawin->strut.bottom = 0;
	drawin->strut.left_start_y = 0;
	drawin->strut.left_end_y = 0;
	drawin->strut.right_start_y = 0;
	drawin->strut.right_end_y = 0;
	drawin->strut.top_start_x = 0;
	drawin->strut.top_end_x = 0;
	drawin->strut.bottom_start_x = 0;
	drawin->strut.bottom_end_x = 0;
	drawin->screen = NULL;
	drawin->drawable = NULL;  /* Set after drawable creation */

	drawin->animation_ref = LUA_NOREF;
	drawin->shape.ref = LUA_NOREF;
	drawin->node->words.radius = -1;

	/* Initialize signal and button arrays */
	signal_array_init(&drawin->signals);
	button_array_init(&drawin->buttons);

	/* No scene nodes: the renderer draws a drawin from its image entries
	 * (shadow, border, content), which the declare pass hands out. */
	drawin->border_need_update = true;

	/* Create drawable object for rendering (AwesomeWM pattern)
	 * Stack: [drawin] */
	drawable_allocator(L);
	/* Stack: [drawin, drawable] */

	/* Store drawable in drawin's uservalue table (AwesomeWM: drawin.c:430)
	 * luaA_object_ref_item stores item and returns pointer */
	drawin->drawable = luaA_object_ref_item(L, -2, -1);
	/* Stack: [drawin] */

	drawin->drawable->owner_type = DRAWABLE_OWNER_DRAWIN;
	drawin->drawable->owner.drawin = drawin;

	/* Class construction passes properties at index 2. ui.box passes its
	 * default screen and attaches the host in drawin_ui_create. */
	if (lua_istable(L, 2)) drawin_assign_screen(L, drawin, -1);

	drawin_weak_table(L);
	lua_pushlightuserdata(L, drawin);
	lua_pushvalue(L, -3);
	lua_rawset(L, -3);
	lua_pop(L, 1);

	return drawin;
}

drawin_t *
drawin_ui_create(lua_State *L, screen_t *screen)
{
	drawin_t *d = drawin_allocator(L);
	d->screen = screen;
	d->node->ui_box = true;
	node_append(screen->node, d->node);
	drawin_set_visible(L, -1, true);
	return d;
}

void
drawin_ui_release(lua_State *L, drawin_t *d)
{
	bool detached = !d->node;
	d->node = NULL;
	luaA_object_push(L, d);
	drawin_set_visible(L, -1, false);
	lua_pop(L, 1);
	if (globalconf.mouse_under.type == UNDER_DRAWIN && globalconf.mouse_under.ptr.drawin == d)
		globalconf.mouse_under.type = UNDER_NONE;
	if (globalconf.drawable_under_mouse == d->drawable) {
		lua_pushnil(L);
		event_drawable_under_mouse(L, -1);
		lua_pop(L, 1);
	}
	if (detached) declare_mark_all_dirty();
	widget_nodes_clear(&d->widgets);
}

/** Collector for drawin objects (AwesomeWM class system)
 * This is called by the garbage collector to clean up resources
 * \param w Drawin object to destroy
 */
static void
drawin_wipe(drawin_t *w)
{
	if (!w)
		return;

	/* Clear any lock surface/cover pointers referencing this drawin */
	some_notify_drawin_destroyed(w);

	/* Retire the renderer's view: the handle so a later resolve answers
	 * NULL, and the entry surfaces the declare pass hands out. */
	node_destroy(w->node);
	w->node = NULL;
	widget_nodes_clear(&w->widgets);


	/* Note: drawable reference cleanup handled by class system */
	w->drawable = NULL;

	/* Free allocated strings */
	if (w->cursor) {
		free(w->cursor);
		w->cursor = NULL;
	}

	/* Wipe button array */
	button_array_wipe(&w->buttons);

    /* During lua_close the global state is already detached. The closing
     * VM releases its registry itself; ordinary collection still unrefs. */
    lua_State *L = globalconf_get_lua_State();
    if (L) {
        drawin_weak_table(L);
        lua_pushlightuserdata(L, w);
        lua_pushnil(L);
        lua_rawset(L, -3);
        lua_pop(L, 1);
        luaL_unref(L, LUA_REGISTRYINDEX, w->animation_ref);
        luaL_unref(L, LUA_REGISTRYINDEX, w->shape.ref);
    }
    w->animation_ref = LUA_NOREF;
    w->shape.ref = LUA_NOREF;
}

/* NOTE: luaA_object_push, luaA_checkdrawin() and luaA_todrawin() are now
 * handled by the class system via luaA_object_push() and LUA_OBJECT_FUNCS
 * macro in drawin.h - no manual implementation needed. This matches AwesomeWM's
 * approach and ensures proper signal emission. */

/* ========================================================================
 * Drawin property getters
 * ======================================================================== */

/** Helper to push geometry as table (used by geometry method) */
static int
luaA_drawin_push_geometry(lua_State *L, drawin_t *drawin)
{
	lua_newtable(L);
	lua_pushinteger(L, drawin->x);
	lua_setfield(L, -2, "x");
	lua_pushinteger(L, drawin->y);
	lua_setfield(L, -2, "y");
	lua_pushinteger(L, drawin->width);
	lua_setfield(L, -2, "width");
	lua_pushinteger(L, drawin->height);
	lua_setfield(L, -2, "height");

	return 1;
}

/** drawin.x - Get x coordinate (AwesomeWM signature: receives drawin pointer) */
static int
luaA_drawin_get_x(lua_State *L, drawin_t *drawin)
{
	lua_pushinteger(L, drawin->x);
	return 1;
}

/** drawin.y - Get y coordinate (AwesomeWM signature) */
static int
luaA_drawin_get_y(lua_State *L, drawin_t *drawin)
{
	lua_pushinteger(L, drawin->y);
	return 1;
}

/** drawin.width - Get width (AwesomeWM signature) */
static int
luaA_drawin_get_width(lua_State *L, drawin_t *drawin)
{
	lua_pushinteger(L, drawin->width);
	return 1;
}

/** drawin.height - Get height (AwesomeWM signature) */
static int
luaA_drawin_get_height(lua_State *L, drawin_t *drawin)
{
	lua_pushinteger(L, drawin->height);
	return 1;
}

/** drawin.visible - Get visibility (AwesomeWM signature) */
static int
luaA_drawin_get_visible(lua_State *L, drawin_t *drawin)
{
	lua_pushboolean(L, drawin->visible);
	return 1;
}

/** drawin.ontop - Get ontop flag (AwesomeWM signature) */
static int
luaA_drawin_get_ontop(lua_State *L, drawin_t *drawin)
{
	lua_pushboolean(L, drawin->ontop);
	return 1;
}

const char *const drawin_sides[] = { "left", "right", "top", "bottom", "between" };
static const char *const aligns[] = { "centered", "start", "end" };

/** drawin.bar - The edge the drawin is a bar at, or nil (declare.c). */
static int
luaA_drawin_get_bar(lua_State *L, drawin_t *drawin)
{
	static const char *const edges[] = { NULL, "top", "bottom", "left", "right" };

	if (!drawin->bar.edge) {
		lua_pushnil(L);
		return 1;
	}
	lua_createtable(L, 0, 5);
	lua_pushstring(L, edges[drawin->bar.edge]);
	lua_setfield(L, -2, "edge");
	lua_pushboolean(L, drawin->bar.reserve);
	lua_setfield(L, -2, "reserve");
	lua_pushboolean(L, drawin->bar.stretch);
	lua_setfield(L, -2, "stretch");
	lua_pushstring(L, aligns[drawin->bar.align]);
	lua_setfield(L, -2, "align");
	lua_createtable(L, 0, 4);
	for (size_t i = 0; i < 4; i++) {
		lua_pushinteger(L, drawin->bar.margins[i]);
		lua_setfield(L, -2, drawin_sides[i]);
	}
	lua_setfield(L, -2, "margins");
	return 1;
}

/** drawin.bar - Make the drawin a bar: a table with `edge` (top, bottom,
 * left or right), `reserve` (false floats it at the edge without reserving
 * space), `margins` (left, right, top, bottom, whole pixels), `stretch`
 * (false keeps the drawin's own length along the edge) and `align` (start,
 * end or centered, for a bar that does not stretch), or nil for a drawin
 * placed by its geometry. */
static int
luaA_drawin_set_bar(lua_State *L, drawin_t *drawin)
{
	static const char *const edges[] = { "top", "bottom", "left", "right" };

	if (lua_isnil(L, -1)) {
		drawin->bar.edge = DRAWIN_EDGE_NONE;
		drawin_update_layer(drawin);
	} else {
		const char *edge;

		luaA_checktable(L, -1);
		lua_getfield(L, -1, "edge");
		edge = luaL_checkstring(L, -1);
		drawin->bar.edge = DRAWIN_EDGE_NONE;
		for (size_t i = 0; i < countof(edges); i++)
			if (strcmp(edge, edges[i]) == 0)
				drawin->bar.edge = (uint8_t)(i + 1);
		drawin_update_layer(drawin);
		if (!drawin->bar.edge)
			luaL_error(L, "bar.edge must be top, bottom, left or right");
		lua_pop(L, 1);
		lua_getfield(L, -1, "reserve");
		drawin->bar.reserve = lua_isnil(L, -1) || lua_toboolean(L, -1);
		lua_pop(L, 1);
		lua_getfield(L, -1, "stretch");
		drawin->bar.stretch = lua_isnil(L, -1) || lua_toboolean(L, -1);
		lua_pop(L, 1);
		lua_getfield(L, -1, "align");
		drawin->bar.align = 0;
		for (size_t i = 1; i < countof(aligns); i++)
			if (lua_isstring(L, -1) && strcmp(lua_tostring(L, -1), aligns[i]) == 0)
				drawin->bar.align = (uint8_t)i;
		lua_pop(L, 1);
		lua_getfield(L, -1, "margins");
		for (size_t i = 0; i < 4; i++) {
			double v = 0;

			if (lua_istable(L, -1)) {
				lua_getfield(L, -1, drawin_sides[i]);
				v = lua_tonumber(L, -1);
				lua_pop(L, 1);
			}
			drawin->bar.margins[i] = (uint16_t)MAX(0, MIN(UINT16_MAX, floor(v + 0.5)));
		}
		lua_pop(L, 1);
	}
	declare_mark_all_dirty();
	luaA_object_emit_signal(L, -3, "property::bar", 0);
	return 0;
}

/* Genuine attachment inputs; no sibling rectangle crosses this boundary. */
static int
luaA_drawin_set_attachment(lua_State *L, drawin_t *d)
{
    typeof(d->attachment) next = {0};
    if (!lua_isnil(L, -1)) {
        luaA_checktable(L, -1);
#define ATTACH_NUMBER(field, low, high) do { lua_getfield(L, -1, #field); \
        double v = lua_isnil(L, -1) ? 0 : luaL_checknumber(L, -1); \
        if (!isfinite(v) || v < (low) || v > (high)) \
            return luaL_error(L, "invalid attachment " #field); \
        next.field = v; lua_pop(L, 1); } while (0)
        ATTACH_NUMBER(kind, 0, 4); ATTACH_NUMBER(target, 0, UINT32_MAX);
        ATTACH_NUMBER(occurrence, 0, UINT32_MAX);
        lua_getfield(L, -1, "host");
        if (lua_isuserdata(L, -1)) {
            drawable_t *host = luaA_checkudata(L, -1, &drawable_class);
            struct node *n = NULL;
            if (host->owner_type == DRAWABLE_OWNER_DRAWIN)
                n = host->owner.drawin->node;
            else if (host->owner_type == DRAWABLE_OWNER_CLIENT)
                n = host->node;
            if (n)
                next.host = (uint32_t)node_handle(n);
        } else {
            double id = lua_isnil(L, -1) ? 0 : luaL_checknumber(L, -1);
            if (!isfinite(id) || id < 0 || id > UINT32_MAX)
                return luaL_error(L, "invalid attachment host");
            next.host = id;
        }
        lua_pop(L, 1);
        ATTACH_NUMBER(parent, 0, 8); ATTACH_NUMBER(own, 0, 8);
        ATTACH_NUMBER(x, -INT_MAX, INT_MAX); ATTACH_NUMBER(y, -INT_MAX, INT_MAX);
        ATTACH_NUMBER(width, 0, UINT16_MAX);
        ATTACH_NUMBER(height, 0, UINT16_MAX);
        ATTACH_NUMBER(width_override, 0, UINT16_MAX);
        ATTACH_NUMBER(gap, 0, UINT16_MAX);
        ATTACH_NUMBER(position, 0, 8);
#undef ATTACH_NUMBER
        lua_getfield(L, -1, "width_override");
        if (lua_isnil(L, -1)) next.width_override = -1;
        lua_pop(L, 1);
        lua_getfield(L, -1, "bounded");
        next.bounded = lua_toboolean(L, -1); lua_pop(L, 1);
        lua_getfield(L, -1, "workarea");
        next.workarea = lua_toboolean(L, -1); lua_pop(L, 1);
        lua_getfield(L, -1, "wsrc");
        next.src[0] = declare_src_parse(lua_tostring(L, -1)); lua_pop(L, 1);
        lua_getfield(L, -1, "hsrc");
        next.src[1] = declare_src_parse(lua_tostring(L, -1)); lua_pop(L, 1);
        lua_getfield(L, -1, "passthrough");
        next.passthrough = lua_toboolean(L, -1); lua_pop(L, 1);
        lua_getfield(L, -1, "hover");
        next.hover = lua_toboolean(L, -1); lua_pop(L, 1);
    }
    if (!memcmp(&next, &d->attachment, sizeof(next))) return 0;
    d->attachment = next;
    drawin_update_layer(d);
    d->attachment_ambiguous = false;
    drawin_mark_dirty(d);
    return 0;
}

static int
luaA_drawin_get_attachment(lua_State *L, drawin_t *d)
{
    if (!d->attachment.kind) { lua_pushnil(L); return 1; }
    lua_newtable(L);
#define ATTACH_NUMBER(field) do { lua_pushnumber(L, d->attachment.field); \
    lua_setfield(L, -2, #field); } while (0)
    ATTACH_NUMBER(kind); ATTACH_NUMBER(target); ATTACH_NUMBER(parent);
    ATTACH_NUMBER(occurrence);
    ATTACH_NUMBER(host);
    ATTACH_NUMBER(own); ATTACH_NUMBER(x); ATTACH_NUMBER(y); ATTACH_NUMBER(width);
    ATTACH_NUMBER(gap); ATTACH_NUMBER(position);
    if (d->attachment.bounded) {
        ATTACH_NUMBER(height);
        lua_pushboolean(L, true); lua_setfield(L, -2, "bounded");
    }
    if (d->attachment.workarea) {
        lua_pushboolean(L, true); lua_setfield(L, -2, "workarea");
    }
    if (d->attachment.width_override >= 0) { ATTACH_NUMBER(width_override); }
#undef ATTACH_NUMBER
    if (d->attachment.src[0]) {
        lua_pushstring(L, declare_src_names[d->attachment.src[0]]); lua_setfield(L, -2, "wsrc");
    }
    if (d->attachment.src[1]) {
        lua_pushstring(L, declare_src_names[d->attachment.src[1]]); lua_setfield(L, -2, "hsrc");
    }
    lua_pushboolean(L, d->attachment.passthrough); lua_setfield(L, -2, "passthrough");
    lua_pushboolean(L, d->attachment.hover); lua_setfield(L, -2, "hover");
    return 1;
}

/** drawin.opacity - Get opacity (AwesomeWM signature) */
static int
luaA_drawin_get_opacity(lua_State *L, drawin_t *drawin)
{
	if (drawin->node->words.opacity < 0)
		lua_pushnil(L);
	else
		lua_pushnumber(L, drawin->node->words.opacity);
	return 1;
}

/** drawin.cursor - Get cursor name (AwesomeWM signature) */
static int
luaA_drawin_get_cursor(lua_State *L, drawin_t *drawin)
{
	lua_pushstring(L, drawin->cursor);
	return 1;
}

/** drawin.type - Get window type (AwesomeWM signature) */
static int
luaA_drawin_get_type(lua_State *L, drawin_t *drawin)
{
	/* Convert enum to string */
	const char *type_str = "normal";
	switch (drawin->type) {
		case WINDOW_TYPE_DESKTOP: type_str = "desktop"; break;
		case WINDOW_TYPE_DOCK: type_str = "dock"; break;
		case WINDOW_TYPE_TOOLBAR: type_str = "toolbar"; break;
		case WINDOW_TYPE_MENU: type_str = "menu"; break;
		case WINDOW_TYPE_UTILITY: type_str = "utility"; break;
		case WINDOW_TYPE_SPLASH: type_str = "splash"; break;
		case WINDOW_TYPE_DIALOG: type_str = "dialog"; break;
		case WINDOW_TYPE_DROPDOWN_MENU: type_str = "dropdown_menu"; break;
		case WINDOW_TYPE_POPUP_MENU: type_str = "popup_menu"; break;
		case WINDOW_TYPE_TOOLTIP: type_str = "tooltip"; break;
		case WINDOW_TYPE_NOTIFICATION: type_str = "notification"; break;
		case WINDOW_TYPE_COMBO: type_str = "combo"; break;
		case WINDOW_TYPE_DND: type_str = "dnd"; break;
		default: type_str = "normal"; break;
	}
	lua_pushstring(L, type_str);
	return 1;
}

static int
luaA_drawin_set_type(lua_State *L, drawin_t *drawin)
{
	window_type_t type;
	const char *type_str;

	if (lua_isnil(L, -1))
		return 0;

	type_str = luaL_checkstring(L, -1);

	if (strcmp(type_str, "desktop") == 0)
		type = WINDOW_TYPE_DESKTOP;
	else if (strcmp(type_str, "dock") == 0)
		type = WINDOW_TYPE_DOCK;
	else if (strcmp(type_str, "splash") == 0)
		type = WINDOW_TYPE_SPLASH;
	else if (strcmp(type_str, "dialog") == 0)
		type = WINDOW_TYPE_DIALOG;
	else if (strcmp(type_str, "menu") == 0)
		type = WINDOW_TYPE_MENU;
	else if (strcmp(type_str, "toolbar") == 0)
		type = WINDOW_TYPE_TOOLBAR;
	else if (strcmp(type_str, "utility") == 0)
		type = WINDOW_TYPE_UTILITY;
	else if (strcmp(type_str, "dropdown_menu") == 0)
		type = WINDOW_TYPE_DROPDOWN_MENU;
	else if (strcmp(type_str, "popup_menu") == 0)
		type = WINDOW_TYPE_POPUP_MENU;
	else if (strcmp(type_str, "tooltip") == 0)
		type = WINDOW_TYPE_TOOLTIP;
	else if (strcmp(type_str, "notification") == 0)
		type = WINDOW_TYPE_NOTIFICATION;
	else if (strcmp(type_str, "combo") == 0)
		type = WINDOW_TYPE_COMBO;
	else if (strcmp(type_str, "dnd") == 0)
		type = WINDOW_TYPE_DND;
	else if (strcmp(type_str, "normal") == 0)
		type = WINDOW_TYPE_NORMAL;
	else {
		warn("Unknown window type '%s'", type_str);
		return 0;
	}

	if (drawin->type != type) {
		drawin->type = type;
		drawin_update_layer(drawin);
		luaA_object_emit_signal(L, -3, "property::type", 0);
	}

	return 0;
}

/** drawin.drawable - Get associated drawable object (AwesomeWM signature)
 * AwesomeWM: drawin.c:641-644 - uses luaA_object_push_item */
static int
luaA_drawin_get_drawable(lua_State *L, drawin_t *drawin)
{
	luaA_object_push_item(L, -2, drawin->drawable);
	return 1;
}

/** drawin.border_width - Get border width (AwesomeWM signature) */
static int
luaA_drawin_get_border_width(lua_State *L, drawin_t *drawin)
{
	lua_pushinteger(L, drawin->node->words.bw[0]);
	return 1;
}

/** drawin.border_width - Set border width (AwesomeWM signature) */
static int
luaA_drawin_set_border_width(lua_State *L, drawin_t *drawin)
{
	int old_width = drawin->node->words.bw[0];
	int new_width = (int)lua_tonumber(L, -1);

	if (new_width < 0)
		new_width = 0;

	for (int i = 0; i < 4; i++)
		drawin->node->words.bw[i] = new_width;

	/* Mark for deferred border update (AwesomeWM pattern) */
	if (old_width != new_width) {
		drawin->border_need_update = true;
		if (drawin->screen && drawin->screen->monitor
				&& drawin->screen->monitor->declare)
			drawin_mark_dirty(drawin);
		else
			declare_mark_all_dirty();
		luaA_object_emit_signal(L, -3, "property::border_width", 0);
	}

	return 0;
}

/** drawin.border_color - Get border color (AwesomeWM signature) */
static int
luaA_drawin_get_border_color(lua_State *L, drawin_t *drawin)
{
	return luaA_window_get_border_color(L, (window_t *)drawin);
}

/** drawin.border_color - Set border color (AwesomeWM signature) */
static int
luaA_drawin_set_border_color(lua_State *L, drawin_t *drawin)
{
	color_t color;
	if (!luaA_tocolor(L, -1, &color))
		return luaL_error(L, "Invalid color format");

	float rgba[4];
	color_to_floats(&color, rgba);
	bool changed = !drawin->border_color_set
		|| memcmp(rgba, drawin->node->words.border, sizeof(rgba));
	memcpy(drawin->node->words.border, rgba, sizeof(rgba));
	drawin->border_color_set = true;
	drawin->border_need_update = true;

	if (changed) {
		if (drawin->screen && drawin->screen->monitor
				&& drawin->screen->monitor->declare)
			drawin_mark_dirty(drawin);
		else
			declare_mark_all_dirty();
	}

	/* Emit signal */
	luaA_object_emit_signal(L, -3, "property::border_color", 0);

	return 0;
}

/** drawin:_buttons([buttons]) - Get or set buttons (AwesomeWM method)
 * This is the internal method called by wibox wrapper
 */
static int
luaA_drawin_buttons_method(lua_State *L)
{
	drawin_t *drawin = luaA_checkdrawin(L, 1);

	/* If argument provided, set buttons */
	if (lua_gettop(L) >= 2) {
		luaA_button_array_set(L, 1, 2, &drawin->buttons);
		/* Emit property signal */
		luaA_awm_object_emit_signal(L, 1, "property::buttons", 0);
		return 0;
	}

	/* Return current buttons */
	return luaA_button_array_get(L, 1, &drawin->buttons);
}

/** drawin:struts() - Get or set struts */
static int
luaA_drawin_struts(lua_State *L)
{
	drawin_t *drawin = luaA_checkdrawin(L, 1);

	/* If argument provided, set struts */
	if (lua_gettop(L) >= 2 && lua_istable(L, 2)) {
		strut_t old_strut = drawin->strut;
		strut_t new_strut = {0};

		lua_getfield(L, 2, "left");
		if (!lua_isnil(L, -1))
			new_strut.left = (int)lua_tonumber(L, -1);
		lua_pop(L, 1);

		lua_getfield(L, 2, "right");
		if (!lua_isnil(L, -1))
			new_strut.right = (int)lua_tonumber(L, -1);
		lua_pop(L, 1);

		lua_getfield(L, 2, "top");
		if (!lua_isnil(L, -1))
			new_strut.top = (int)lua_tonumber(L, -1);
		lua_pop(L, 1);

		lua_getfield(L, 2, "bottom");
		if (!lua_isnil(L, -1))
			new_strut.bottom = (int)lua_tonumber(L, -1);
		lua_pop(L, 1);

		/* Update struts */
		drawin->strut = new_strut;

		/* Emit signal if struts changed */
		if (old_strut.left != new_strut.left ||
		    old_strut.right != new_strut.right ||
		    old_strut.top != new_strut.top ||
		    old_strut.bottom != new_strut.bottom) {
			lua_pushvalue(L, 1);  /* Push drawin */
			luaA_awm_object_emit_signal(L, -1, "property::struts", 0);
			lua_pop(L, 1);
		}

		return 0;
	}

	/* Return current struts */
	lua_newtable(L);
	lua_pushinteger(L, drawin->strut.left);
	lua_setfield(L, -2, "left");
	lua_pushinteger(L, drawin->strut.right);
	lua_setfield(L, -2, "right");
	lua_pushinteger(L, drawin->strut.top);
	lua_setfield(L, -2, "top");
	lua_pushinteger(L, drawin->strut.bottom);
	lua_setfield(L, -2, "bottom");

	return 1;
}

/* ========================================================================
 * Drawin property setters (with signal emission)
 * ======================================================================== */

/** Move and resize drawin (AwesomeWM pattern - takes stack index)
 * \param L The Lua VM state.
 * \param udx The drawin stack index.
 * \param x The new x coordinate.
 * \param y The new y coordinate.
 * \param width The new width.
 * \param height The new height.
 * \param solved Publish a solved box without invalidating declarations.
 */
static void
drawin_moveresize(lua_State *L, int udx, int x, int y, int width, int height, bool solved)
{
	drawin_t *drawin = luaA_checkudata(L, udx, &drawin_class);
	int old_x = drawin->x;
	int old_y = drawin->y;
	int old_width = drawin->width;
	int old_height = drawin->height;

	/* Update geometry */
	drawin->x = x;
	drawin->y = y;
	if (width > 0)
		drawin->width = width;
	if (height > 0)
		drawin->height = height;
	drawin->geometry_dirty = true;

	/* Authored sizes invalidate the drawable; solved sizes only publish. */
	if (drawin->drawable) {
		drawable_t *d = drawin->drawable;
		int old_dwidth = d->geometry.width;
		int old_dheight = d->geometry.height;

		d->geometry.x = drawin->x;
		d->geometry.y = drawin->y;
		d->geometry.width = drawin->width;
		d->geometry.height = drawin->height;

		if (!(drawin->node && drawin->node->ui_box) && !solved
				&& (old_dwidth != drawin->width || old_dheight != drawin->height)) {
			luaA_object_push_item(L, udx, drawin->drawable);
			luaA_object_emit_signal(L, -1, "property::surface", 0);
			lua_pop(L, 1);
		}
	}

	if (!(drawin->node && drawin->node->ui_box)) {
		if (old_x != drawin->x || old_y != drawin->y || old_width != drawin->width || old_height != drawin->height)
			luaA_object_emit_signal(L, udx, "property::geometry", 0);
		if (old_x != drawin->x)
			luaA_object_emit_signal(L, udx, "property::x", 0);
		if (old_y != drawin->y)
			luaA_object_emit_signal(L, udx, "property::y", 0);
		if (old_width != drawin->width)
			luaA_object_emit_signal(L, udx, "property::width", 0);
		if (old_height != drawin->height)
			luaA_object_emit_signal(L, udx, "property::height", 0);
	}

    /* An animated attachment can pass through a neighboring output. Keep
     * its declaring screen until an authored geometry change moves it. */
    if ((!solved || !drawin->animation.enabled)
            && (old_x != drawin->x || old_y != drawin->y)) {
        drawin_assign_screen(L, drawin, udx);
    }

	/* Size change requires border entry refresh */
	if (old_width != drawin->width || old_height != drawin->height)
		drawin->border_need_update = true;

	/* Authored geometry re-declares all outputs because a move can
	 * change which screen the drawin sits on. */
	if (!solved && (old_x != drawin->x || old_y != drawin->y
			|| old_width != drawin->width || old_height != drawin->height))
		declare_mark_all_dirty();
}

/** Reassign a drawin after its screen has been removed.
 * The caller must remove the old screen from the screen list first so the
 * coordinate lookup cannot select the invalid screen again. */
void
luaA_drawin_reassign_screen(lua_State *L, drawin_t *drawin)
{
	screen_t *old_screen;

	if (!drawin)
		return;

	old_screen = drawin->screen;
	/* A hidden drawin is not in the object registry: nothing to signal */
	luaA_object_push(L, drawin);
	drawin_reassign_screen(L, drawin, lua_isnil(L, -1) ? 0 : -1);
	lua_pop(L, 1);

	if (old_screen != drawin->screen)
		declare_mark_all_dirty();
}

void
luaA_drawin_set_solved_geometry(lua_State *L, drawin_t *drawin,
        int x, int y, int width, int height)
{
    luaA_object_push(L, drawin);
    if (luaA_toudata(L, -1, &drawin_class))
        drawin_moveresize(L, -1, x, y, width, height, true);
    lua_pop(L, 1);
}

/** Set drawin visibility (AwesomeWM pattern - takes stack index)
 * \param L The Lua VM state.
 * \param udx The drawin stack index.
 * \param v The visible value.
 */
static void
drawin_set_visible(lua_State *L, int udx, bool v)
{
	if (declare_in_frame())
		luaL_error(L, "drawin visibility changed from inside a frame");
	drawin_t *drawin = luaA_checkudata(L, udx, &drawin_class);
	if (drawin->visible == v)
		return;  /* No change */

	drawin->visible = v;

	/* Update globalconf.drawins array to track visible drawins
	 * This matches AwesomeWM's drawin_map/unmap pattern (drawin.c:385-402) */
	if (v) {
		/* Its screen was removed while no other screen existed */
		if (!drawin->screen)
			drawin_assign_screen(L, drawin, udx);

		/* Add to visible drawins array if not already present */
		bool already_in_array = false;
		foreach(item, globalconf.drawins) {
			if (*item == drawin) {
				already_in_array = true;
				break;
			}
		}
		if (!already_in_array) {
			drawin_array_append(&globalconf.drawins, drawin);
			node_append(drawin->node->parent, drawin->node);
		}

		/* Register drawin in object registry so luaA_object_push() can find it
		 * (AwesomeWM drawin.c:389-391) */
		lua_pushvalue(L, udx);
		luaA_object_ref_class(L, -1, &drawin_class);

		if (drawin->drawable && !(drawin->node && drawin->node->ui_box))
			drawin_update_drawing(L, udx);
	} else {
		/* Unregister from object registry (AwesomeWM drawin.c:402) */
		luaA_object_unref(L, drawin);

		/* Remove from visible drawins array */
		foreach(item, globalconf.drawins) {
			if (*item == drawin) {
				drawin_array_remove(&globalconf.drawins, item);
				break;
			}
		}
	}

	/* Emit signal using the passed stack index (matches AwesomeWM exactly) */
	if (drawin->node && !drawin->node->ui_box)
		luaA_object_emit_signal(L, udx, "property::visible", 0);

	/* Box constructors and detach dirty once after their node edits. */
	if (drawin->node && !drawin->node->ui_box) declare_mark_all_dirty();

}

/** Apply pending geometry changes */
void
luaA_drawin_apply_geometry(drawin_t *drawin)
{
	drawin->geometry_dirty = false;
}

/** Refresh all visible drawins (AwesomeWM compatibility)
 * Called from some_refresh() main loop. Geometry was already recorded by
 * drawin_moveresize(); the declare pass reads geometry and border style.
 */
void
drawin_refresh(void)
{
	foreach(item, globalconf.drawins)
	{
		drawin_t *d = *item;

		if (d->geometry_dirty) {
			d->geometry_dirty = false;
		}

	}
}

/* ========================================================================
 * Drawin Lua API - object methods (metamethods)
 * ======================================================================== */

/** drawin:geometry([geom]) - Get or set geometry
 * geom can be {x=, y=, width=, height=} table
 */
static int
luaA_drawin_geometry(lua_State *L)
{
	drawin_t *drawin = luaA_checkdrawin(L, 1);

	/* If table argument provided, set geometry */
	if (lua_gettop(L) >= 2 && lua_istable(L, 2)) {
		int x = drawin->x, y = drawin->y;
		int width = drawin->width, height = drawin->height;

		lua_getfield(L, 2, "x");
		if (!lua_isnil(L, -1))
			x = (int)round(lua_tonumber(L, -1));
		lua_pop(L, 1);

		lua_getfield(L, 2, "y");
		if (!lua_isnil(L, -1))
			y = (int)round(lua_tonumber(L, -1));
		lua_pop(L, 1);

		lua_getfield(L, 2, "width");
		if (!lua_isnil(L, -1))
			width = (int)ceil(lua_tonumber(L, -1));
		lua_pop(L, 1);

		lua_getfield(L, 2, "height");
		if (!lua_isnil(L, -1))
			height = (int)ceil(lua_tonumber(L, -1));
		lua_pop(L, 1);

		drawin_moveresize(L, 1, x, y, width, height, false);

		return 0;
	}

	/* Return current geometry */
	return luaA_drawin_push_geometry(L, drawin);
}

/** drawin:__tostring - Convert to string */
static int
luaA_drawin_tostring(lua_State *L)
{
	drawin_t *drawin = luaA_checkdrawin(L, 1);
	lua_pushfstring(L, "drawin{x=%d, y=%d, width=%d, height=%d, visible=%s}",
	                drawin->x, drawin->y, drawin->width, drawin->height,
	                drawin->visible ? "true" : "false");
	return 1;
}

/** drawin:__gc - Garbage collector */
static int
luaA_drawin_gc(lua_State *L)
{
	drawin_t *drawin = luaA_todrawin(L, 1);

	if (drawin) {
		/* Clean up signals */
		signal_array_wipe(&drawin->signals);

		/* Note: drawable is stored in drawin's uservalue table via luaA_object_ref_item,
		 * so it will be garbage collected when the drawin is collected. No explicit unref needed. */
		drawin->drawable = NULL;

		/* Free allocated strings */
		if (drawin->cursor) {
			free(drawin->cursor);
			drawin->cursor = NULL;
		}

		/* Wipe button array */
		button_array_wipe(&drawin->buttons);

		/* Retire the renderer's view and drop the retained leaves at the
		 * next frame */
		node_destroy(drawin->node);
		drawin->node = NULL;
		widget_nodes_clear(&drawin->widgets);

		declare_mark_all_dirty();
	}
	return 0;
}

/* ========================================================================
 * Drawin class setup
 * ======================================================================== */

/* ========================================================================
 * Property setters (AwesomeWM signature: lua_State *L, drawin_t *drawin)
 * Value is at -1, object is at -3 for signal emission
 * ======================================================================== */

/** Set the drawin visibility (AwesomeWM signature).
 * \param L The Lua VM state.
 * \param drawin The drawin object.
 * \return The number of elements pushed on stack.
 */
static int
luaA_drawin_set_visible(lua_State *L, drawin_t *drawin)
{
	drawin_set_visible(L, -3, luaA_checkboolean(L, -1));
	return 0;
}

/** Set the drawin on top status (AwesomeWM signature).
 * \param L The Lua VM state.
 * \param drawin The drawin object.
 * \return The number of elements pushed on stack.
 */
static int
luaA_drawin_set_ontop(lua_State *L, drawin_t *drawin)
{
	bool b = luaA_checkboolean(L, -1);
	if(b != drawin->ontop)
	{
		drawin->ontop = b;
		drawin_update_layer(drawin);
		luaA_object_emit_signal(L, -3, "property::ontop", 0);
	}
	return 0;
}

/** Set the drawin cursor (AwesomeWM signature).
 * \param L The Lua VM state.
 * \param drawin The drawin object.
 * \return The number of elements pushed on stack.
 */
static int
luaA_drawin_set_cursor(lua_State *L, drawin_t *drawin)
{
	const char *buf = luaL_checkstring(L, -1);
	if(buf)
	{
		/* In Wayland, cursor is applied when pointer enters drawin (motionnotify).
		 * We can't validate cursor names like X11's xcursor_new() does. */
		p_delete(&drawin->cursor);
		drawin->cursor = a_strdup(buf);
		luaA_object_emit_signal(L, -3, "property::cursor", 0);
	}
	return 0;
}

/** Set the drawin x (AwesomeWM signature).
 * \param L The Lua VM state.
 * \param drawin The drawin object.
 * \return The number of elements pushed on stack.
 */
static int
luaA_drawin_set_x(lua_State *L, drawin_t *drawin)
{
	int x = (int)round(lua_tonumber(L, -1));
	drawin_moveresize(L, -3, x, drawin->y, drawin->width, drawin->height, false);
	return 0;
}

/** Set the drawin y (AwesomeWM signature).
 * \param L The Lua VM state.
 * \param drawin The drawin object.
 * \return The number of elements pushed on stack.
 */
static int
luaA_drawin_set_y(lua_State *L, drawin_t *drawin)
{
	int y = (int)round(lua_tonumber(L, -1));
	drawin_moveresize(L, -3, drawin->x, y, drawin->width, drawin->height, false);
	return 0;
}

/** Set the drawin width (AwesomeWM signature).
 * \param L The Lua VM state.
 * \param drawin The drawin object.
 * \return The number of elements pushed on stack.
 */
static int
luaA_drawin_set_width(lua_State *L, drawin_t *drawin)
{
	int width = (int)ceil(lua_tonumber(L, -1));
	if (width < 1) width = 1;
	drawin_moveresize(L, -3, drawin->x, drawin->y, width, drawin->height, false);
	return 0;
}

/** Set the drawin height (AwesomeWM signature).
 * \param L The Lua VM state.
 * \param drawin The drawin object.
 * \return The number of elements pushed on stack.
 */
static int
luaA_drawin_set_height(lua_State *L, drawin_t *drawin)
{
	int height = (int)ceil(lua_tonumber(L, -1));
	if (height < 1) height = 1;
	drawin_moveresize(L, -3, drawin->x, drawin->y, drawin->width, height, false);
	return 0;
}

/** Set the drawin opacity (AwesomeWM signature).
 * \param L The Lua VM state.
 * \param drawin The drawin object.
 * \return The number of elements pushed on stack.
 */
static int
luaA_drawin_set_opacity(lua_State *L, drawin_t *drawin)
{
	double opacity;

	if(lua_isnil(L, -1))
		opacity = -1;
	else
	{
		opacity = lua_tonumber(L, -1);
		if(opacity < 0 || opacity > 1)
			return 0;  /* Invalid value, ignore (matches AwesomeWM) */
	}

	float value = (float)opacity;
	if(drawin->node->words.opacity != value)
	{
		if (declare_in_frame())
			return luaL_error(L, "widget tree changed from inside a frame");
		bool was_opaque = drawin->node->words.opacity < 0 || drawin->node->words.opacity == 1;
		drawin->node->words.opacity = value;
		/* Declaration applies opacity to content, leaving border and shadow unchanged. */
		declare_mark_all_dirty();
		if (was_opaque != (value < 0 || value == 1)) {
			luaA_object_push_item(L, -3, drawin->drawable);
			luaA_object_emit_signal(L, -1, "property::_clay_opaque", 0);
			lua_pop(L, 1);
		}
		luaA_object_emit_signal(L, -3, "property::opacity", 0);
	}
	return 0;
}

/** drawin.shadow - Get shadow configuration */
static int
luaA_drawin_get_shadow(lua_State *L, drawin_t *drawin)
{
	if (drawin->node->words.shadow) {
		shadow_config_to_lua(L, drawin->node->words.shadow);
	} else {
		const shadow_config_t *eff = shadow_get_effective_config(NULL, true);
		if (eff->enabled) {
			shadow_config_to_lua(L, eff);
		} else {
			lua_pushboolean(L, false);
		}
	}
	return 1;
}

/** drawin.shadow - Set shadow configuration */
static int
luaA_drawin_set_shadow(lua_State *L, drawin_t *drawin)
{
	shadow_config_t new_config;

	if (!shadow_config_from_lua(L, -1, &new_config, true)) {
		return luaL_error(L, "%s", lua_tostring(L, -1));
	}

	/* Allocate or update config */
	if (!drawin->node->words.shadow) {
		drawin->node->words.shadow = malloc(sizeof(shadow_config_t));
		if (!drawin->node->words.shadow)
			return luaL_error(L, "out of memory");
	}
	*drawin->node->words.shadow = new_config;

	declare_mark_all_dirty();

	luaA_object_emit_signal(L, -3, "property::shadow", 0);
	return 0;
}

/* Policies contain small tables of transition settings. Copy both directions
 * so editing a returned table cannot disagree with the parsed transition. */
static void
copy_animation(lua_State *L, int index)
{
    index = luaA_absindex(L, index);
    if (!lua_istable(L, index)) { lua_pushvalue(L, index); return; }
    luaL_checkstack(L, 5, "copying animation policy");
    lua_newtable(L);
    lua_pushnil(L);
    while (lua_next(L, index)) {
        lua_pushvalue(L, -2);
        copy_animation(L, -2);
        lua_rawset(L, -5);
        lua_pop(L, 1);
    }
}

static int
luaA_drawin_get_animation(lua_State *L, drawin_t *d)
{
    if (d->animation_ref != LUA_NOREF) lua_rawgeti(L, LUA_REGISTRYINDEX, d->animation_ref);
    else lua_pushnil(L);
    if (!d->animation_foreign) copy_animation(L, -1);
    return 1;
}

/* Counts the changes to the theme's animation keys. It starts above the 0 a
 * new wibox holds. */
static unsigned animation_theme = 1;

void
drawin_animation_theme_changed(void)
{
    animation_theme++;
}

/* A wibox's transition is its panel word: its policy over the theme
 * defaults. Assignment resolves it with warnings, and the frame resolves it
 * again after a theme change (drawin_animations_refresh). */
static void
drawin_resolve_animation(lua_State *L, int udx, drawin_t *d, bool warn)
{
    udx = luaA_absindex(L, udx);
    d->animation_theme = animation_theme;
    if (d->animation_disabled || d->animation_foreign || (d->node && d->node->ui_box))
        return;
    lua_pushvalue(L, udx);
    lua_getglobal(L, "require");
    lua_pushliteral(L, "somewm.animation");
    lua_call(L, 1, 1);
    lua_getfield(L, -1, "panel_word");
    lua_remove(L, -2);
    /* luaA_dofunction takes the function above its arguments. */
    if (!luaA_dofunction(L, 1, 1)) return;
    d->animation = (struct widget_transition){0};
    if (lua_istable(L, -1)) widget_read_transition_table(L, -1, &d->animation, warn);
    lua_pop(L, 1);
}

/* Resolves each visible wibox whose transition predates the last theme
 * change. A write to the table beautiful.get() returns is not counted, so it
 * applies when the wibox is next assigned a policy. */
void
drawin_animations_refresh(lua_State *L)
{
    foreach(item, globalconf.drawins) {
        if ((*item)->animation_theme == animation_theme) continue;
        luaA_object_push(L, *item);
        drawin_resolve_animation(L, -1, *item, false);
        lua_pop(L, 1);
    }
}

static int
luaA_drawin_set_animation(lua_State *L, drawin_t *d)
{
    int value = lua_gettop(L);
    lua_getglobal(L, "require");
    lua_pushliteral(L, "somewm.animation_policy");
    lua_call(L, 1, 1);
    lua_getfield(L, -1, "prepare");
    lua_remove(L, -2);
    lua_pushvalue(L, value - 2);
    lua_pushvalue(L, value);
    lua_pushliteral(L, "drawin");
    lua_call(L, 3, 2);
    bool foreign = lua_toboolean(L, -1);
    lua_pop(L, 1);
    d->animation_disabled = lua_isboolean(L, -1) && !lua_toboolean(L, -1);
    int ref = lua_isnil(L, -1) ? LUA_NOREF : luaL_ref(L, LUA_REGISTRYINDEX);
    if (ref == LUA_NOREF) lua_pop(L, 1);
    luaL_unref(L, LUA_REGISTRYINDEX, d->animation_ref);
    d->animation_ref = ref;
    d->animation_foreign = foreign;
    d->animation = (struct widget_transition){0};
    drawin_resolve_animation(L, value - 2, d, true);
    declare_mark_all_dirty();
    luaA_object_emit_signal(L, -3, "property::animation", 0);
    return 0;
}

static int
luaA_drawin_get_shape(lua_State *L, drawin_t *d)
{
	if (d->shape.ref != LUA_NOREF)
		lua_rawgeti(L, LUA_REGISTRYINDEX, d->shape.ref);
	else if (d->node->words.radius >= 0)
		lua_pushnumber(L, d->node->words.radius);
	else
		lua_pushnil(L);
	return 1;
}

static int
luaA_drawin_set_shape(lua_State *L, drawin_t *d)
{
	int type = lua_type(L, -1);
	if (type != LUA_TNIL && type != LUA_TNUMBER && type != LUA_TFUNCTION)
		return luaL_error(L, "shape must be nil, a number or a function");
	bool same = d->shape.ref == LUA_NOREF
		&& ((type == LUA_TNIL && d->node->words.radius < 0)
			|| (type == LUA_TNUMBER && lua_tonumber(L, -1) == d->node->words.radius));
	if (type == LUA_TFUNCTION && d->shape.ref != LUA_NOREF) {
		lua_rawgeti(L, LUA_REGISTRYINDEX, d->shape.ref);
		same = lua_rawequal(L, -1, -2);
		lua_pop(L, 1);
	}
	if (same)
		return 0;
	luaL_unref(L, LUA_REGISTRYINDEX, d->shape.ref);
	d->shape.ref = LUA_NOREF;
	d->node->words.radius = type == LUA_TNUMBER ? lua_tonumber(L, -1) : -1;
	if (type == LUA_TFUNCTION) {
		lua_pushvalue(L, -1);
		d->shape.ref = luaL_ref(L, LUA_REGISTRYINDEX);
	}
	d->shape.shape.gen++;
	drawin_mark_dirty(d);
	luaA_object_emit_signal(L, -3, "property::shape", 0);
	return 0;
}

static int
luaA_drawin_get_input_passthrough(lua_State *L, drawin_t *d)
{
	lua_pushboolean(L, d->input_passthrough);
	return 1;
}

static int
luaA_drawin_set_input_passthrough(lua_State *L, drawin_t *d)
{
	d->input_passthrough = lua_toboolean(L, -1);
	luaA_object_emit_signal(L, -3, "property::input_passthrough", 0);
	return 0;
}

static int
luaA_drawin_get_shape_mask(lua_State *L, drawin_t *d)
{
	lua_pushnil(L);
	return 1;
}

static int
luaA_drawin_set_shape_mask(lua_State *L, drawin_t *d)
{
	if (!d->shape_mask_warned) {
		warn("drawin: shape_bounding, shape_clip and shape_input are not read, set wibox.shape");
		d->shape_mask_warned = true;
	}
	return 0;
}

/** Get all drawins into a table.
 * @treturn table A table with drawins.
 * @staticfct get
 */
int
luaA_drawin_get(lua_State *L)
{
	int i = 1;

	lua_newtable(L);

	foreach(d, globalconf.drawins) {
		if ((*d)->node && (*d)->node->ui_box) continue;
		luaA_object_push(L, *d);
		lua_rawseti(L, -2, i++);
	}

	return 1;
}

/** Create a new drawin.
 * \param L The Lua VM state.
 * \return The number of elements pushed on stack.
 */
static int
luaA_drawin_new(lua_State *L)
{
	luaA_class_new(L, &drawin_class);

	return 1;
}

/* Drawin class methods - added to the drawin CLASS table (not instances)
 * LUA_CLASS_METHODS adds: set_index_miss_handler, set_newindex_miss_handler,
 * connect_signal, disconnect_signal, emit_signal, instances, set_fallback */
const luaL_Reg drawin_methods[] = {
	LUA_CLASS_METHODS(drawin)
	{ "get", luaA_drawin_get },
	{ "__call", luaA_drawin_new },
	{ NULL, NULL }
};

/* Drawin metatable methods - added to instance metatables
 * LUA_OBJECT_META adds instance signal methods: connect_signal, disconnect_signal, emit_signal
 * LUA_CLASS_META adds: __index, __newindex for property handling
 */
const luaL_Reg drawin_meta[] = {
	LUA_OBJECT_META(drawin)
	LUA_CLASS_META
	/* Keep __tostring and __gc, but let class system handle __index/__newindex */
	{ "__tostring", luaA_drawin_tostring },
	{ "__gc", luaA_drawin_gc },
	/* Instance methods (still valid with class system) */
	{ "geometry", luaA_drawin_geometry },
	{ "struts", luaA_drawin_struts },
	{ "_buttons", luaA_drawin_buttons_method },
	/* NOTE: LUA_OBJECT_META provides connect_signal/emit_signal/disconnect_signal
	 * using the class system's environment table storage. DO NOT override them
	 * with custom versions, or signals won't work! */
	{ NULL, NULL }
};

/** Setup drawin class using AwesomeWM class system
 * This replaces the old manual metatable setup with luaA_class_setup()
 */
void
drawin_class_setup(lua_State *L)
{
	/* Setup drawin class using AwesomeWM's class infrastructure
	 * This creates:
	 * - A CLASS TABLE with methods (set_index_miss_handler, etc.)
	 * - An __call metamethod to make the class callable (constructor)
	 * - Proper __index/__newindex that respect property getters/setters
	 * - Signal infrastructure for class and instance signals
	 */
	luaA_class_setup(L, &drawin_class, "drawin",
	                 NULL,  /* No parent class (window_class is X11-specific) */
	                 (lua_class_allocator_t) drawin_allocator,
	                 (lua_class_collector_t) drawin_wipe,
	                 NULL,  /* No checker function (uses default) */
	                 NULL,  /* Property getter fallback - no fallback for now */
	                 NULL,  /* Property setter fallback - no fallback for now */
	                 drawin_methods,  /* Class-level methods */
	                 drawin_meta);    /* Instance metatable methods */

	const lua_class_property_t properties[] = {
		{ "drawable", NULL, (lua_class_propfunc_t) luaA_drawin_get_drawable, NULL },
		{ "animation", (lua_class_propfunc_t) luaA_drawin_set_animation, (lua_class_propfunc_t) luaA_drawin_get_animation, (lua_class_propfunc_t) luaA_drawin_set_animation },
		{ "visible", (lua_class_propfunc_t) luaA_drawin_set_visible, (lua_class_propfunc_t) luaA_drawin_get_visible, (lua_class_propfunc_t) luaA_drawin_set_visible },
		{ "ontop", (lua_class_propfunc_t) luaA_drawin_set_ontop, (lua_class_propfunc_t) luaA_drawin_get_ontop, (lua_class_propfunc_t) luaA_drawin_set_ontop },
		{ "attachment", (lua_class_propfunc_t) luaA_drawin_set_attachment, (lua_class_propfunc_t) luaA_drawin_get_attachment, (lua_class_propfunc_t) luaA_drawin_set_attachment },
		{ "bar", (lua_class_propfunc_t) luaA_drawin_set_bar, (lua_class_propfunc_t) luaA_drawin_get_bar, (lua_class_propfunc_t) luaA_drawin_set_bar },
		{ "cursor", (lua_class_propfunc_t) luaA_drawin_set_cursor, (lua_class_propfunc_t) luaA_drawin_get_cursor, (lua_class_propfunc_t) luaA_drawin_set_cursor },
		{ "x", (lua_class_propfunc_t) luaA_drawin_set_x, (lua_class_propfunc_t) luaA_drawin_get_x, (lua_class_propfunc_t) luaA_drawin_set_x },
		{ "y", (lua_class_propfunc_t) luaA_drawin_set_y, (lua_class_propfunc_t) luaA_drawin_get_y, (lua_class_propfunc_t) luaA_drawin_set_y },
		{ "width", (lua_class_propfunc_t) luaA_drawin_set_width, (lua_class_propfunc_t) luaA_drawin_get_width, (lua_class_propfunc_t) luaA_drawin_set_width },
		{ "height", (lua_class_propfunc_t) luaA_drawin_set_height, (lua_class_propfunc_t) luaA_drawin_get_height, (lua_class_propfunc_t) luaA_drawin_set_height },
		{ "type", (lua_class_propfunc_t) luaA_drawin_set_type, (lua_class_propfunc_t) luaA_drawin_get_type, (lua_class_propfunc_t) luaA_drawin_set_type },
		{ "_opacity", (lua_class_propfunc_t) luaA_drawin_set_opacity, (lua_class_propfunc_t) luaA_drawin_get_opacity, (lua_class_propfunc_t) luaA_drawin_set_opacity },
		{ "shadow", (lua_class_propfunc_t) luaA_drawin_set_shadow, (lua_class_propfunc_t) luaA_drawin_get_shadow, (lua_class_propfunc_t) luaA_drawin_set_shadow },
		{ "border_width", (lua_class_propfunc_t) luaA_drawin_set_border_width, (lua_class_propfunc_t) luaA_drawin_get_border_width, (lua_class_propfunc_t) luaA_drawin_set_border_width },
		{ "_border_width", (lua_class_propfunc_t) luaA_drawin_set_border_width, (lua_class_propfunc_t) luaA_drawin_get_border_width, (lua_class_propfunc_t) luaA_drawin_set_border_width },
		{ "border_color", (lua_class_propfunc_t) luaA_drawin_set_border_color, (lua_class_propfunc_t) luaA_drawin_get_border_color, (lua_class_propfunc_t) luaA_drawin_set_border_color },
		{ "_border_color", (lua_class_propfunc_t) luaA_drawin_set_border_color, (lua_class_propfunc_t) luaA_drawin_get_border_color, (lua_class_propfunc_t) luaA_drawin_set_border_color },
		{ "input_passthrough", (lua_class_propfunc_t) luaA_drawin_set_input_passthrough, (lua_class_propfunc_t) luaA_drawin_get_input_passthrough, (lua_class_propfunc_t) luaA_drawin_set_input_passthrough },
		{ "shape", (lua_class_propfunc_t) luaA_drawin_set_shape, (lua_class_propfunc_t) luaA_drawin_get_shape, (lua_class_propfunc_t) luaA_drawin_set_shape },
		{ "shape_bounding", (lua_class_propfunc_t) luaA_drawin_set_shape_mask, (lua_class_propfunc_t) luaA_drawin_get_shape_mask, (lua_class_propfunc_t) luaA_drawin_set_shape_mask },
		{ "shape_clip", (lua_class_propfunc_t) luaA_drawin_set_shape_mask, (lua_class_propfunc_t) luaA_drawin_get_shape_mask, (lua_class_propfunc_t) luaA_drawin_set_shape_mask },
		{ "shape_input", (lua_class_propfunc_t) luaA_drawin_set_shape_mask, (lua_class_propfunc_t) luaA_drawin_get_shape_mask, (lua_class_propfunc_t) luaA_drawin_set_shape_mask },
	};
	luaA_class_add_properties(&drawin_class, properties, countof(properties));
}

/** Setup drawin module - register class and add to capi
 * This is called during luaA_init() to expose drawin API to Lua
 */
void
luaA_drawin_setup(lua_State *L)
{
	/* Setup class using luaA_class_setup()
	 * This automatically:
	 * - Creates a CLASS TABLE as global 'drawin'
	 * - Adds class methods (set_index_miss_handler, etc.)
	 * - Makes it callable via __call metamethod (constructor)
	 * - Sets up signal infrastructure
	 */
	drawin_class_setup(L);

	/* Get or create capi table */
	lua_getglobal(L, "capi");
	if (lua_isnil(L, -1)) {
		lua_pop(L, 1);
		lua_newtable(L);
		lua_pushvalue(L, -1);
		lua_setglobal(L, "capi");
	}

	/* Get the drawin class (already registered as global by luaA_class_setup) */
	lua_getglobal(L, "drawin");

	/* Set capi.drawin = drawin class table */
	lua_setfield(L, -2, "drawin");

	lua_pop(L, 1);  /* Pop capi table */
}
