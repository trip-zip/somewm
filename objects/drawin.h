#ifndef DRAWIN_H
#define DRAWIN_H

#include <lua.h>
#include <stdbool.h>
#include <cairo.h>
#include "../somewm_types.h"
#include "objects/window.h"  /* For WINDOW_OBJECT_HEADER */
#include "../color.h"
#include "signal.h"
#include "common/luaclass.h"  /* For lua_class_t */
#include "common/luaobject.h"  /* For LUA_OBJECT_FUNCS macro */
#include "shadow.h"           /* Shadow configuration */
#include "../render.h"
#include "../widget.h"
#include "../render_image.h"  /* For struct image_entry */

struct widget_shape {
	struct render_shape shape;
	int ref;
};

/* Forward declarations */
struct screen_t;
struct drawable_t;
struct widget_node;

typedef struct drawin_t {
	WINDOW_OBJECT_HEADER           /* Base window fields from AwesomeWM */

	/* Geometry */
	int x;
	int y;
	int width;
	int height;
	bool ui_dirty;
	bool geometry_dirty;           /* Pending geometry update flag */

	/* Properties */
    int animation_ref;
    bool animation_foreign;
    bool animation_disabled;
    struct widget_transition animation;
    /* The theme change count animation was resolved at. */
    unsigned animation_theme;
	bool visible;                  /* Is drawin currently displayed? */
	bool ontop;                    /* Should drawin be above other windows? */
	char *cursor;                  /* Mouse cursor name (e.g., "left_ptr") */

	/* Screen assignment */
	struct screen_t *screen;       /* Which screen this drawin belongs to */

	/* Drawable for rendering (AwesomeWM pattern: stored in uservalue table)
	 * Pointer retrieved via luaA_object_ref_item, pushed via luaA_object_push_item */
	struct drawable_t *drawable;   /* Direct C pointer for callback access */

	struct widget_shape shape;
	bool shape_mask_warned;
	bool input_passthrough;

	/* Native shadow style; tiles are shared by the renderer. */
	struct render_shadow shadow;

	/* The described widget tree (widget.h) and its image entries in
	 * preorder. Empty until the drawable's first compile stores a tree,
	 * which is what lets a visible drawin declare (declare.c). */
	struct widget_tree widgets;

	/* A bar at an edge of its screen (awful.wibar): declared in the
	 * output's flow at that edge, where it reserves its thickness and
	 * margins, or floating over the output at the same edge when it is
	 * ontop or reserves nothing. A bar that does not stretch keeps its own
	 * length along the edge, aligned within it. Edge 0 is a drawin placed
	 * by its geometry. */
	struct {
		uint8_t edge;
		bool reserve;
		uint16_t margins[4];   /* left, right, top, bottom */
		bool stretch;
		uint8_t align;         /* 0 centered, 1 the start, 2 the end */
	} bar;
    struct {
        uint8_t kind; /* 1 popup, 2 tooltip, 3 launcher, 4 notification */
        uint32_t target; /* Lua widget identity, 0 means OUTPUT. */
        uint32_t host; /* Optional declare handle ID, 0 searches visible hosts. */
        uint32_t occurrence; /* Event placement token, 0 selects an unambiguous target. */
        uint8_t parent, own; /* Clay attach point */
        float x, y, width, height;
        float width_override; /* Negative means no fixed theme width. */
        bool bounded; /* A launcher grows within WORKAREA using authored maxima. */
        bool workarea; /* A corner point of WORKAREA, not of the screen. */
        uint8_t src[2]; /* enum declare_src of width and height, from wsrc and hsrc */
        uint16_t gap;
        uint8_t position;
        bool passthrough, hover;
    } attachment;
    bool attachment_ambiguous; /* Suppress repeated reports until inputs change. */
} drawin_t;

enum drawin_edge {
	DRAWIN_EDGE_NONE,
	DRAWIN_EDGE_TOP,
	DRAWIN_EDGE_BOTTOM,
	DRAWIN_EDGE_LEFT,
	DRAWIN_EDGE_RIGHT,
};

extern const char *const drawin_sides[5];
int luaA_drawin_get(lua_State *L);
drawin_t *drawin_ui_create(lua_State *L, struct screen_t *screen);
void drawin_ui_release(lua_State *L, drawin_t *d);

bool drawin_widget_host(drawin_t *d, struct widget_host *out);
/* Rectangular attachment borders are native Clay paint, without a raster. */

/* Metatable name for drawin userdata */
#define DRAWIN_MT "drawin"

/* AwesomeWM class system - drawin class variable */
extern lua_class_t drawin_class;

/* Generate helper functions for drawin class (new, push, check, etc.) */
LUA_OBJECT_FUNCS(drawin_class, drawin_t, drawin)

/* Drawin-specific wrappers for class system check/to functions */
static inline drawin_t *
luaA_checkdrawin(lua_State *L, int idx)
{
	return (drawin_t *)luaA_checkudata(L, idx, &drawin_class);
}

static inline drawin_t *
luaA_todrawin(lua_State *L, int idx)
{
	return (drawin_t *)luaA_toudata(L, idx, &drawin_class);
}

/* Drawin class setup and lifecycle */
void luaA_drawin_setup(lua_State *L);
void drawin_class_setup(lua_State *L);
bool drawin_push_weak(lua_State *L, drawin_t *d);
void drawin_animation_theme_changed(void);
void drawin_animations_refresh(lua_State *L);

/* Reassign after the drawin's screen is removed */
void luaA_drawin_reassign_screen(lua_State *L, drawin_t *drawin);

/* Drawin geometry synchronization */
void luaA_drawin_apply_geometry(drawin_t *drawin);
void luaA_drawin_set_solved_geometry(lua_State *L, drawin_t *drawin,
        int x, int y, int width, int height);

void drawin_update_layer(drawin_t *drawin);

/* Mark the output this drawin is on stale, so the next frame re-declares it.
 * A no-op for a drawin with no screen yet, or a screen with no monitor. */
void drawin_mark_dirty(drawin_t *drawin);

/* Drawin refresh cycle (called from main event loop) */
void drawin_refresh(void);

/* Object signal support
 * Note: luaA_object_emit_signal() is now declared in awm_luaobject.h
 * as it's a generic function for all object types (defined in awm_luaobject.c) */

#endif /* DRAWIN_H */
