/*
 * xwayland.c - XWayland X11 compatibility layer
 *
 * Handles X11 client lifecycle, configuration, activation, and EWMH
 * initialization for XWayland surfaces.
 */

#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <wayland-server-core.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_fractional_scale_v1.h>
#include <wlr/types/wlr_xcursor_manager.h>
#include <wlr/xcursor.h>
#include <wlr/xwayland.h>
#include <xcb/xcb.h>
#include <xcb/xcb_icccm.h>

#include "somewm.h"
#include "somewm_api.h"
#include "event_queue.h"
#include "xwayland.h"
#include "declare.h"
#include "globalconf.h"
#include "common/luaobject.h"
#include "objects/signal.h"
#include "client.h"
#include "ewmh.h"
#include "common/util.h"

/* Listener helpers */

#include "window.h"
#include "somewm_internal.h"

/* Local listeners */
static struct wl_listener new_xwayland_surface;
static struct wl_listener xwayland_ready_listener;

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
	some_event_queue_signal(L, -3, SIG_REQUEST_ACTIVATE, 2);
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

	/* X11 can associate a new surface after unmap destroyed its nodes. */
	if (!c->node) {
		c->node = declare_node_create(NULL, NODE_CLIENT, DECLARE_KIND_CLIENT, c);
		c->node->words.opacity = -1;
		c->border_color_set = false;
	}

	LISTEN(&surface->events.map, &c->map, mapnotify);
	LISTEN(&surface->events.unmap, &c->unmap, unmapnotify);
	/* XWayland can commit its initial shm buffer before WL_SURFACE_SERIAL
	 * pairs the surface, so wlroots's commit listener never saw it. */
	if (wlr_surface_has_buffer(surface))
		wlr_surface_map(surface);
}

static void
xwayland_configure_changed(Client *c)
{
    lua_State *L = globalconf_get_lua_State();
    luaA_object_push(L, c);
    luaA_object_emit_signal(L, -1, "property::_x11_configure", 0);
    lua_pop(L, 1);
    if (c->mon && c->mon->declare) declare_output_mark_dirty(c->mon->declare);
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
		/* Unmanaged geometry is the client's own; record it and let the
		 * next frame declare the tree at the new box. */
		c->geometry = (struct wlr_box){.x = event->x, .y = event->y,
				.width = event->width, .height = event->height};
		declare_mark_all_dirty();
		wlr_xwayland_surface_configure(c->surface.xwayland,
				event->x, event->y, event->width, event->height);
		return;
	}
	/* Preserve only the requested fields. wlroots fills omitted fields with
	 * current content geometry; those must not become frame constraints. */
	if (event->mask & XCB_CONFIG_WINDOW_X) c->x11_configure.requested.x = event->x;
	if (event->mask & XCB_CONFIG_WINDOW_Y) c->x11_configure.requested.y = event->y;
	if (event->mask & XCB_CONFIG_WINDOW_WIDTH) c->x11_configure.requested.width = event->width;
	if (event->mask & XCB_CONFIG_WINDOW_HEIGHT) c->x11_configure.requested.height = event->height;
	c->x11_configure.mask |= event->mask;
	if (++c->x11_configure.serial == 0) ++c->x11_configure.serial;
	c->x11_configure.pending = true;

	/* The declaration must see the request before a dirty frame can answer
	 * it. This signal schedules Lua's layout pass; it changes no geometry. */
	xwayland_configure_changed(c);
}

/* Invalidate a cached protocol-sized declaration when Lua or compositor
 * policy authors a newer frame. It must not settle over that newer intent. */
void
xwayland_geometry_authored(Client *c)
{
    if (c->client_type != X11) return;
    c->x11_configure.mask = 0;
    if (++c->x11_configure.serial == 0) ++c->x11_configure.serial;
}

/* The protocol adapter supplies content intent and a gravity reference;
 * the Lua composite fits the frame around the content in Clay. */
int
luaA_client_get_x11_configure(lua_State *L, Client *c)
{
    if (c->client_type != X11 || !c->x11_configure.pending) return 0;
    struct wlr_box frame = c->x11_configure.frame;
    struct wlr_box content = c->x11_configure.content;
    struct wlr_box request = c->x11_configure.requested;
    uint16_t mask = c->x11_configure.mask;
    if (frame.width <= 0) {
        /* Before its first solve there are no published decorations. */
        frame = content = (struct wlr_box) {c->surface.xwayland->x,
            c->surface.xwayland->y, c->surface.xwayland->width,
            c->surface.xwayland->height};
    }
    int gravity = XCB_GRAVITY_NORTH_WEST;
    if (c->surface.xwayland->size_hints &&
            (c->surface.xwayland->size_hints->flags & XCB_ICCCM_SIZE_HINT_P_WIN_GRAVITY))
        gravity = c->surface.xwayland->size_hints->win_gravity;
    if (gravity < XCB_GRAVITY_NORTH_WEST || gravity > XCB_GRAVITY_STATIC)
        gravity = XCB_GRAVITY_NORTH_WEST;

    lua_createtable(L, 0, 12);
#define FIELD(name, value) do { lua_pushinteger(L, (value)); lua_setfield(L, -2, (name)); } while (0)
    FIELD("serial", c->x11_configure.serial);
    if (!mask) return 1;
    if (mask & XCB_CONFIG_WINDOW_WIDTH) FIELD("width", request.width);
    if (mask & XCB_CONFIG_WINDOW_HEIGHT) FIELD("height", request.height);
    FIELD("gravity", gravity);
    xcb_size_hints_t *hints = c->surface.xwayland->size_hints;
    if (c->size_hints_honor && hints) {
        if (hints->flags & XCB_ICCCM_SIZE_HINT_P_MIN_SIZE) {
            if (hints->min_width > 0) FIELD("min_width", hints->min_width);
            if (hints->min_height > 0) FIELD("min_height", hints->min_height);
        }
        if (hints->flags & XCB_ICCCM_SIZE_HINT_P_MAX_SIZE) {
            if (hints->max_width > 0 && hints->max_width < 1000000) FIELD("max_width", hints->max_width);
            if (hints->max_height > 0 && hints->max_height < 1000000) FIELD("max_height", hints->max_height);
        }
    }
    /* StaticGravity references the content origin. Translate that input
     * using the measured solve, without calculating decoration layout. */
    FIELD("x", mask & XCB_CONFIG_WINDOW_X ? request.x -
        (gravity == XCB_GRAVITY_STATIC ? content.x - frame.x : 0) : frame.x);
    FIELD("y", mask & XCB_CONFIG_WINDOW_Y ? request.y -
        (gravity == XCB_GRAVITY_STATIC ? content.y - frame.y : 0) : frame.y);
    FIELD("reference_width", mask & XCB_CONFIG_WINDOW_X ?
        (mask & XCB_CONFIG_WINDOW_WIDTH ? request.width : content.width) : frame.width);
    FIELD("reference_height", mask & XCB_CONFIG_WINDOW_Y ?
        (mask & XCB_CONFIG_WINDOW_HEIGHT ? request.height : content.height) : frame.height);
#undef FIELD
    return 1;
}

bool
xwayland_managed(Client *c)
{
    return c && c->client_type == X11 && !client_is_unmanaged(c) && c->window != XCB_NONE;
}

/* Only the completed reconciliation publishes managed X11 geometry. The
 * frame's request serial proves that this declaration consumed the intent,
 * including a denied request or an accepted request that changed nothing. */
void
xwayland_publish_geometry(Client *c, struct wlr_box frame, uint32_t request_serial)
{
    struct wlr_box content = c->surface_box;
    if (!xwayland_managed(c) || !client_surface(c) || !client_surface(c)->mapped
            || content.width <= 0 || content.height <= 0)
        return;
    bool pending = c->x11_configure.pending;
    if ((pending || request_serial) && request_serial != c->x11_configure.serial) return;
    struct wlr_box previous_frame = c->x11_configure.frame;
    struct wlr_box previous_content = c->x11_configure.content;
    c->x11_configure.frame = frame;
    c->x11_configure.content = content;
    struct wlr_xwayland_surface *xs = c->surface.xwayland;
    /* A first solve, or changed decorations, can change StaticGravity's
     * content-origin reference. Redeclare against the measured inset before
     * replying; never guess a titlebar extent in the protocol handler. */
    if (pending && xs->size_hints
            && (xs->size_hints->flags & XCB_ICCCM_SIZE_HINT_P_WIN_GRAVITY)
            && xs->size_hints->win_gravity == XCB_GRAVITY_STATIC
            && (((c->x11_configure.mask & XCB_CONFIG_WINDOW_X)
                    && (previous_frame.width <= 0 || content.x - frame.x != previous_content.x - previous_frame.x))
                || ((c->x11_configure.mask & XCB_CONFIG_WINDOW_Y)
                    && (previous_frame.height <= 0 || content.y - frame.y != previous_content.y - previous_frame.y)))) {
        xwayland_configure_changed(c);
        return;
    }
    if (xs->fullscreen != c->fullscreen)
        wlr_xwayland_surface_set_fullscreen(xs, c->fullscreen);
    if (pending || xs->x != content.x || xs->y != content.y
            || xs->width != content.width || xs->height != content.height)
        wlr_xwayland_surface_configure(xs, content.x, content.y,
            content.width, content.height);
    c->x11_configure.pending = false;
    c->x11_configure.mask = 0;
}

/* Sends an output's managed X11 clients, bottom first, to the X server as
 * their stacking order. changed says the list differs from the last one sent.
 * An unchanged list is sent again only when wlroots restacked one of its
 * windows since, which it does every time a window maps. */
void
xwayland_publish_order(Client *const *clients, size_t len, bool changed)
{
    struct wlr_xwayland_surface *upper = NULL;

    /* stack_link is wlroots' record of the X stack, bottom first. */
    for (size_t i = 0; !changed && i + 1 < len; i++)
        changed = clients[i]->surface.xwayland->stack_link.next
            != &clients[i + 1]->surface.xwayland->stack_link;
    if (!changed) return;
    for (size_t i = len; i > 0; i--) {
        struct wlr_xwayland_surface *surface = clients[i - 1]->surface.xwayland;
        if (!upper || surface->stack_link.next != &upper->stack_link)
            wlr_xwayland_surface_restack(surface, upper,
                upper ? XCB_STACK_MODE_BELOW : XCB_STACK_MODE_ABOVE);
        upper = surface;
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
	c->node = declare_node_create(NULL, NODE_CLIENT, DECLARE_KIND_CLIENT, c);
	c->node->words.opacity = -1;
	/* client_new() leaves the client on the Lua stack at index -1 */

	/* Assign unique client ID (Sway-style incrementing counter) */
	c->id = next_client_id++;
	/* Honored by default, as the property documents. */
	c->size_hints_honor = true;

	/* Link to XWayland surface (adapts X11 window linkage to XWayland) */
	xsurface->data = c;
	c->surface.xwayland = xsurface;
	c->client_type = X11;
	/* Set the window ID for EWMH/X11 property lookups */
	c->window = xsurface->window_id;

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
	some_event_queue_signal(L, -2, SIG_REQUEST_URGENT, 1);

	/* Handle input focus hint (XCB_ICCCM_WM_HINT_INPUT)
	 * If input hint is set and false, client should not receive focus */
	if (hints->flags & XCB_ICCCM_WM_HINT_INPUT)
		c->nofocus = !hints->input;

	/* Handle window group (XCB_ICCCM_WM_HINT_WINDOW_GROUP) */
	if (hints->flags & XCB_ICCCM_WM_HINT_WINDOW_GROUP)
		client_set_group_window(L, -1, hints->window_group);

	lua_pop(L, 1);
	printstatus();
}

static void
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
		wlr_xwayland_set_cursor(xwayland, wlr_xcursor_image_get_buffer(xcursor->images[0]),
			xcursor->images[0]->hotspot_x, xcursor->images[0]->hotspot_y);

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

void
xwayland_setup(void)
{
	if ((xwayland = wlr_xwayland_create(dpy, compositor, 1))) {
		wl_signal_add(&xwayland->events.ready,
			(xwayland_ready_listener.notify = xwaylandready,
			 &xwayland_ready_listener));
		wl_signal_add(&xwayland->events.new_surface,
			(new_xwayland_surface.notify = createnotifyx11,
			 &new_xwayland_surface));

		setenv("DISPLAY", xwayland->display_name, 1);
	} else {
		fprintf(stderr, "failed to setup XWayland X server, continuing without it\n");
	}
}

void
xwayland_cleanup(void)
{
	if (xwayland) {
		wl_list_remove(&new_xwayland_surface.link);
		wl_list_remove(&xwayland_ready_listener.link);
		wlr_xwayland_destroy(xwayland);
		xwayland = NULL;
	}
}
