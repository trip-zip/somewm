/* window.c - Window lifecycle, geometry and surface tracking */

#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
#include <wayland-server-core.h>
#include <wlr/types/wlr_compositor.h>
#include <wlr/types/wlr_cursor.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_fractional_scale_v1.h>
#include <wlr/types/wlr_foreign_toplevel_management_v1.h>
#include <wlr/types/wlr_layer_shell_v1.h>
#include <wlr/types/wlr_output.h>
#include <wlr/types/wlr_output_layout.h>
#include <wlr/types/wlr_seat.h>
#include <wlr/types/wlr_session_lock_v1.h>
#include <wlr/types/wlr_subcompositor.h>
#include <wlr/types/wlr_xcursor_manager.h>
#include <wlr/types/wlr_xdg_decoration_v1.h>
#include <wlr/types/wlr_xdg_shell.h>
#include <wlr/util/log.h>
#include <wlr/xwayland.h>
#include <xcb/xcb.h>
#include "xwayland.h"

#include "somewm.h"
#include "somewm_api.h"
#include "window.h"
#include <wlr/types/wlr_presentation_time.h>
#include "event_queue.h"
#include "monitor.h"
#include "protocols.h"
#include "input.h"
#include "globalconf.h"
#include "client.h"
#include "common/luaobject.h"
#include "common/lualib.h"
#include "common/util.h"
#include "objects/client.h"
#include "objects/screen.h"
#include "objects/output.h"
#include "objects/drawin.h"
#include "objects/drawable.h"
#include "objects/tag.h"
#include "objects/layer_surface.h"
#include "objects/signal.h"
#include "objects/button.h"
#include "ewmh.h"
#include "property.h"
#include "shadow.h"
#include "declare.h"
#include "render.h"
#include "event.h"
#include "draw.h"
#include "objects/spawn.h"

/* macros */

#include "focus.h"
#include "somewm_internal.h"
#include "bench.h"

struct wl_list popups;

/* forward declarations */
void commitpopup(struct wl_listener *listener, void *data);
void createdecoration(struct wl_listener *listener, void *data);
void createpopup(struct wl_listener *listener, void *data);
void destroydecoration(struct wl_listener *listener, void *data);
void destroypopup(struct wl_listener *listener, void *data);
void popup_unconstrain(Popup *p);
void repositionpopup(struct wl_listener *listener, void *data);
void requestdecorationmode(struct wl_listener *listener, void *data);

/* listener structs */
struct wl_listener new_xdg_toplevel = {.notify = createnotify};
struct wl_listener new_xdg_popup = {.notify = createpopup};
struct wl_listener new_xdg_decoration = {.notify = createdecoration};

/* Popup protocol objects can outlive their parent's node. */
void
popup_nodes_detach(struct node *parent)
{
	if (!parent) return;
	Popup *p;
	wl_list_for_each(p, &popups, link)
		if (node_contains(parent, p->node->parent))
			node_append(declare_node_root(NULL), p->node);
}

void
client_node_destroy(Client *c)
{
	popup_nodes_detach(c->node);

	for (int bar = 0; bar < CLIENT_TITLEBAR_COUNT; bar++) {
		drawable_t *d = c->titlebar[bar].drawable;
		if (d) {
			node_destroy(d->node);
			d->node = NULL;
		}
	}
	node_destroy(c->node);
	c->node = NULL;
	c->surface_node = NULL;
	c->render_owner = NULL;
}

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

	if (!m || !m->wlr_output->enabled)
		return;

	/* Get Lua state */
	L = globalconf_get_lua_State();
	if (!L)
		return;

	/* Node visibility is not set here: the reconciler owns the enabled
	 * bit, and this mark makes it re-derive one. */
	if (m->declare)
		declare_output_mark_dirty(m->declare);

	/* Safety check: if not initialized yet, skip Lua arrange */
	if (!globalconf.screens.tab) {
		return;
	}

	/* Find screen_t for this Monitor */
	screen = luaA_screen_get_by_monitor(L, m);
	if (!screen || !screen->valid) {
		return;
	}

	arrange_lua_screen(L, screen);

	motionnotify(0, NULL, 0, 0, 0, 0);
	some_recompute_idle_inhibit();
}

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
			WLR_XDG_TOPLEVEL_WM_CAPABILITIES_FULLSCREEN |
			WLR_XDG_TOPLEVEL_WM_CAPABILITIES_MAXIMIZE |
			WLR_XDG_TOPLEVEL_WM_CAPABILITIES_MINIMIZE);

	/* A set_maximized that arrived before this commit already ran through
	 * maximizenotify() into c->maximized; client_configure_to_box() puts
	 * it on the wire once the client is mapped. Nothing to fold in here. */

	if (c->decoration)
		requestdecorationmode(&c->set_decoration_mode, c->decoration);
	/* Send the workarea as a bounds hint and let the client pick its own
	 * initial size. Forcing set_size to the workarea here would make
	 * clients opened under awful.layout.suit.floating fill the screen,
	 * because floating.arrange() is a no-op and never resizes them. */
	if (m && !client_is_unmanaged(c))
		client_set_bounds(c, m->w.width, m->w.height);
	wlr_xdg_toplevel_set_size(c->surface.xdg->toplevel, 0, 0);
}

static void client_apply_surface_clip(Client *c);
static void configure_retry_arm(Client *c);
static int64_t monotonic_msec(void);

/* The size the last commit drew, kept when it is neither the size of the
 * configure the commit acknowledges nor the box the last solve gave the
 * surface: the composite draws it (awful.client.clay). A configure that
 * left the size to the client (0) is matched by any size until a solve
 * gives the surface a box. Queued emits the signal at the next drain, for
 * a caller inside the render pass. */
static void
client_committed_update(Client *c, bool queued)
{
	struct wlr_box committed = c->surface.xdg->geometry;
	struct wlr_xdg_toplevel_state *asked = &c->surface.xdg->toplevel->current;
	struct wlr_box *box = &c->surface_box;
	if (wlr_box_empty(&committed))
		committed = (struct wlr_box) { 0, 0, client_surface(c)->current.width,
			client_surface(c)->current.height };
	bool same = asked->width && asked->height
		? committed.width == asked->width && committed.height == asked->height
		: wlr_box_empty(box);
	same = same || (committed.width == box->width && committed.height == box->height);
	int width = same ? 0 : committed.width, height = same ? 0 : committed.height;
	if (width == c->committed_width && height == c->committed_height)
		return;
	lua_State *L = globalconf_get_lua_State();

	c->committed_width = width;
	c->committed_height = height;
	c->configure_retries = 0;
	c->configure_retry_msec = monotonic_msec();
	luaA_object_push(L, c);
	if (queued)
		some_event_queue_signal0(L, -1, SIG_PROPERTY_COMMITTED_SIZE);
	else
		luaA_object_emit_signal(L, -1, "property::_committed_size", 0);
	lua_pop(L, 1);
	if (c->mon && c->mon->declare)
		declare_output_mark_dirty(c->mon->declare);
}

void
commitnotify(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, commit);

	/* Skip initial commit - handled by initialcommitnotify */
	if (c->surface.xdg->initial_commit)
		return;

	struct wlr_box geometry = c->surface.xdg->geometry;
	if (geometry.x != c->surface_origin.x || geometry.y != c->surface_origin.y) {
		c->surface_origin = (struct render_surface_origin){geometry.x, geometry.y};
		if (c->mon && c->mon->declare)
			declare_output_mark_dirty(c->mon->declare);
	}

#ifdef SOMEWM_BENCH
	bench_manage_end(c);
#endif

	client_committed_update(c, false);

	/* mark a pending resize as completed */
	if (c->resize) {
		if (c->resize <= c->surface.xdg->current.configure_serial) {
			c->resize = 0;
			/* clients_settle skips pending resizes; publish the solved geometry
			 * on a new frame now that this commit has acknowledged the size. */
			if (c->mon && c->mon->declare)
				declare_output_mark_dirty(c->mon->declare);
		}
	}

	/* Only call resize() for floating or fullscreen clients.
	 * Tiled clients have their geometry managed by the Lua layout engine,
	 * which may intentionally position clients offscreen (e.g. carousel
	 * layout). resize() calls applybounds() which would clamp offscreen
	 * clients back to the monitor workarea. For tiled clients, run the
	 * configure leg directly to update clip and re-send the configure
	 * event without clamping. */
	if (some_client_get_floating(c) || c->fullscreen) {
		resize(c, c->geometry, (some_client_get_floating(c) && !c->fullscreen));
	} else {
		client_configure_to_box(c);
	}

	configure_retry_arm(c);

	struct wlr_xdg_toplevel_state *hints = &c->surface.xdg->toplevel->current;
	int32_t bounds[4] = { hints->min_width, hints->min_height,
		hints->max_width, hints->max_height };
	if (memcmp(bounds, c->xdg_bounds, sizeof(bounds))) {
		lua_State *L = globalconf_get_lua_State();

		memcpy(c->xdg_bounds, bounds, sizeof(bounds));
		luaA_object_push(L, c);
		luaA_object_emit_signal(L, -1, "property::size_hints", 0);
		lua_pop(L, 1);
	}
}

static void
popup_node_attach(Popup *p)
{
	struct wlr_surface *surface = p->popup->parent;
	if (!surface) return;
	struct node *parent = NULL;
	Popup *other;
	wl_list_for_each(other, &popups, link)
		if (other != p && other->popup->base->surface == surface) {
			parent = other->node;
			break;
		}
	if (!parent) {
		Client *c = NULL;
		LayerSurface *l = NULL;
		int type = toplevel_from_wlr_surface(surface, &c, &l);
		if (type == LayerShell && l) parent = l->node;
		else if (type >= 0 && c) parent = c->surface_node ? c->surface_node : c->node;
	}
	if (parent && p->node->parent != parent)
		node_append(parent, p->node);
}

/* The popup's toplevel and its output; -1 with no toplevel yet. */
static int
popup_toplevel(Popup *p, Client **c, LayerSurface **l, Monitor **m)
{
	int type = toplevel_from_wlr_surface(p->popup->base->surface, c, l);

	*m = type == LayerShell ? (*l ? (*l)->mon : NULL)
		: type >= 0 && *c ? (*c)->mon : NULL;
	return type;
}

/* A popup change (commit, reposition, map, destroy) re-declares its output. */
static void
popup_dirty(Popup *p)
{
	Client *c = NULL;
	LayerSurface *l = NULL;
	Monitor *m;

	if (popup_toplevel(p, &c, &l, &m) >= 0 && m && m->declare)
		declare_output_mark_dirty(m->declare);
}

void
popup_unconstrain(Popup *p)
{
	LayerSurface *l = NULL;
	Client *c = NULL;
	Monitor *m;
	struct wlr_box box;
	int type = popup_toplevel(p, &c, &l, &m);

	if (type < 0 || !m)
		return;
	if (type == LayerShell) {
		box = m->m;
		box.x -= m->m.x + l->geom.x;
		box.y -= m->m.y + l->geom.y;
	} else {
		int bw = client_border(c);

		box = m->w;
		box.x -= c->geometry.x + bw
			+ (c->fullscreen ? 0 : c->titlebar[CLIENT_TITLEBAR_LEFT].size);
		box.y -= c->geometry.y + bw
			+ (c->fullscreen ? 0 : c->titlebar[CLIENT_TITLEBAR_TOP].size);
	}
	wlr_xdg_popup_unconstrain_from_box(p->popup, &box);
	popup_dirty(p);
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

	popup_dirty(p);
	/* Invalidate the handle before freeing the popup the renderer resolves. */
	popup_nodes_detach(p->node);
	node_destroy(p->node);

	wl_list_remove(&p->link);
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
	Monitor *m;

	popup_node_attach(p);
	/* Every commit may change the size or geometry the leaf declares. */
	if (!p->popup->base->initial_commit) {
		popup_dirty(p);
		return;
	}
	if (!p->popup->parent || popup_toplevel(p, &c, &l, &m) < 0)
		return;
	if (!m) {
		wlr_xdg_popup_destroy(p->popup);
		return;
	}

	popup_unconstrain(p);
}

void
createdecoration(struct wl_listener *listener, void *data)
{
	struct wlr_xdg_toplevel_decoration_v1 *deco = data;
	Client *c = deco->toplevel->base->data;
	if (!c)
		return;
	c->decoration = deco;

	LISTEN(&deco->events.request_mode, &c->set_decoration_mode, requestdecorationmode);
	LISTEN(&deco->events.destroy, &c->destroy_decoration, destroydecoration);

	requestdecorationmode(&c->set_decoration_mode, deco);
}

static void
client_parent_changed(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, set_parent);
	/* mapnotify resolves the initial parent after attaching the client node. */
	if (!client_is_mapped(c))
		return;
	struct wlr_xdg_toplevel *parent = c->surface.xdg->toplevel->parent;
	lua_State *L = globalconf_get_lua_State();
	luaA_object_push(L, c);
	client_set_transient_for(L, -1, parent ? parent->base->data : NULL);
	lua_pop(L, 1);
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
	c->node = declare_node_create(NULL, NODE_CLIENT, DECLARE_KIND_CLIENT, c);
	c->node->words.opacity = -1;
	/* client_new() leaves the client on the Lua stack at index -1 */

	/* Assign unique client ID (Sway-style incrementing counter) */
	c->id = next_client_id++;

	/* Honored by default, as the property documents. */
	c->size_hints_honor = true;

	/* Link to Wayland surface (adapts X11 window linkage to Wayland) */
	toplevel->base->data = c;
	c->surface.xdg = toplevel->base;
	c->client_type = XDGShell;

	LISTEN(&toplevel->base->surface->events.commit, &c->initial_commit, initialcommitnotify);
	LISTEN(&toplevel->base->surface->events.map, &c->map, mapnotify);
	LISTEN(&toplevel->base->surface->events.unmap, &c->unmap, unmapnotify);
	LISTEN(&toplevel->events.destroy, &c->destroy, destroynotify);
	LISTEN(&toplevel->events.request_fullscreen, &c->request_fullscreen, fullscreennotify);
	LISTEN(&toplevel->events.request_maximize, &c->maximize, maximizenotify);
	LISTEN(&toplevel->events.request_minimize, &c->minimize, minimizenotify);
	LISTEN(&toplevel->events.set_title, &c->set_title, updatetitle);
	LISTEN(&toplevel->events.set_parent, &c->set_parent, client_parent_changed);

	/* Note: property_register_wayland_listeners() is called in mapnotify() after
	 * the client is fully registered in Lua. Calling it here would fail because
	 * luaA_object_push() can't find the client reference yet. */

	/* Add to global clients array (matches AwesomeWM client_manage line 2202)
	 * Duplicate client on stack, then take a reference for the array */
	lua_pushvalue(L, -1);
	client_array_push(&globalconf.clients, luaA_object_ref(L, -1));

	/* Keep client on Lua stack - it will be used by mapnotify() later
	 * DO NOT emit manage signal here - AwesomeWM emits it at end of client_manage,
	 * which corresponds to our mapnotify() event (when the window is actually mapped) */
	lua_pop(L, 1);
}

void
createpopup(struct wl_listener *listener, void *data)
{
	/* This event is raised when a client (either xdg-shell or layer-shell)
	 * creates a new popup. */
	struct wlr_xdg_popup *popup = data;
	Popup *p = ecalloc(1, sizeof(*p));

	p->node = declare_node_create(NULL, NODE_SURFACE, DECLARE_KIND_POPUP, p);
	p->popup = popup;
	p->node->layer = LAYER_WIBOX_ONTOP;
	wl_list_insert(popups.prev, &p->link);
	popup_node_attach(p);

	LISTEN(&popup->base->surface->events.commit, &p->commit, commitpopup);
	LISTEN(&popup->events.reposition, &p->reposition, repositionpopup);
	LISTEN(&popup->events.destroy, &p->destroy, destroypopup);
}

void
destroydecoration(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, destroy_decoration);

	wl_list_remove(&c->destroy_decoration.link);
	wl_list_remove(&c->set_decoration_mode.link);
	c->decoration = NULL;
}

struct wl_list unmapped_clients = { &unmapped_clients, &unmapped_clients };

static void
client_destroy_toplevel_handle(Client *c)
{
	if (!c->toplevel_handle)
		return;
	wl_list_remove(&c->foreign_request_activate.link);
	wl_list_remove(&c->foreign_request_close.link);
	wl_list_remove(&c->foreign_request_fullscreen.link);
	wl_list_remove(&c->foreign_request_maximize.link);
	wl_list_remove(&c->foreign_request_minimize.link);
	wlr_foreign_toplevel_handle_v1_destroy(c->toplevel_handle);
	c->toplevel_handle = NULL;
}

/** Remove all wl_listeners and timers from a client.
 * Handles XDG vs XWayland, mapped vs unmapped states, decoration,
 * foreign_toplevel listeners, and the configure retry timer.
 */
void
client_remove_all_listeners(client_t *c)
{
	if (c->configure_retry) {
		wl_event_source_remove(c->configure_retry);
		c->configure_retry = NULL;
	}
	wl_list_remove(&c->destroy.link);
	wl_list_remove(&c->set_title.link);
	wl_list_remove(&c->request_fullscreen.link);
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
	{
		wl_list_remove(&c->set_parent.link);
		wl_list_remove(&c->initial_commit.link);
		/* The commit listener exists only while the client is mapped:
		 * mapnotify registers it and unmapnotify removes it. */
		if (c->surface_node) {
			wl_list_remove(&c->commit.link);
		}
		wl_list_remove(&c->map.link);
		wl_list_remove(&c->unmap.link);
		wl_list_remove(&c->maximize.link);
		wl_list_remove(&c->minimize.link);
	}
	/* Clean up foreign toplevel handle if not already done by unmapnotify */
	client_destroy_toplevel_handle(c);
	/* Clean up decoration listeners if decoration exists */
	if (c->decoration) {
		wl_list_remove(&c->set_decoration_mode.link);
		wl_list_remove(&c->destroy_decoration.link);
		c->decoration = NULL;
	}
}

void
client_reregister_listeners(client_t *c)
{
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
	{
		struct wlr_xdg_toplevel *toplevel = c->surface.xdg->toplevel;

		/* Core XDG listeners (from createnotify) */
		LISTEN(&toplevel->events.destroy, &c->destroy, destroynotify);
		LISTEN(&toplevel->events.request_fullscreen, &c->request_fullscreen, fullscreennotify);
		LISTEN(&toplevel->events.request_maximize, &c->maximize, maximizenotify);
		LISTEN(&toplevel->events.request_minimize, &c->minimize, minimizenotify);
		LISTEN(&toplevel->events.set_title, &c->set_title, updatetitle);
		LISTEN(&toplevel->events.set_parent, &c->set_parent, client_parent_changed);

		if (c->surface_node) {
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
	 * For normal lifecycle: unmap -> unmapnotify calls client_unmanage -> destroy -> destroynotify (skip unmanage).
	 * For edge case: destroy without unmap -> client still in array, destroynotify must call client_unmanage. */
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
fullscreennotify(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, request_fullscreen);
	/* Guard against stale XWayland client after client_unmanage() */
	if (c->client_type == X11 && c->window == XCB_NONE)
		return;
	setfullscreen(c, client_wants_fullscreen(c));
}

/* ========== APPEARANCE HELPER FUNCTIONS ========== */
/* These functions read appearance settings from beautiful.* (Lua theme system)
 * with fallbacks to globalconf defaults. This achieves AwesomeWM compatibility:
 * themes can customize appearance without recompiling C code. */

/** Get focus color from beautiful.border_focus or globalconf default */
const float *
get_focuscolor(void)
{
	/* TODO: Add beautiful.border_focus parsing (hex string to RGBA)
	 * For now, just return globalconf default */
	return globalconf.appearance.focuscolor;
}

/** Get border color from beautiful.border_normal or globalconf default */
const float *
get_bordercolor(void)
{
	/* TODO: Add beautiful.border_normal parsing (hex string to RGBA)
	 * For now, just return globalconf default */
	return globalconf.appearance.bordercolor;
}

/* Re-entrance guard for wl_display_flush_clients() from inside a Wayland
 * signal emit such as surface->events.map. flush_clients can notice that a
 * peer client has hung up and synchronously call wl_client_destroy(), which
 * tears down every wl_resource the client owns, including the surface
 * whose map signal is currently being emitted. wlroots then aborts on
 *   assert(wl_list_empty(&surface->events.map.listener_list))
 * in surface_handle_resource_destroy. Defer the flush via
 * wl_event_loop_add_idle() so it runs after the signal emit unwinds.
 *
 * Coalesce repeated requests from the same dispatch cycle into a single
 * idle callback (matches the wlroots `surface->configure_idle` /
 * `output->idle_frame` pattern). A burst of mapnotify() calls (e.g. a
 * session restore opening many clients at once) would otherwise queue
 * one redundant flush per call. */
static struct wl_event_source *pending_flush_source;

static void
flush_clients_idle(void *data)
{
	struct wl_display *display = data;
	pending_flush_source = NULL;
	wl_display_flush_clients(display);
}

void
schedule_flush_clients(struct wl_display *display)
{
	struct wl_event_loop *loop;

	if (pending_flush_source != NULL)
		return;

	loop = wl_display_get_event_loop(display);
	pending_flush_source = wl_event_loop_add_idle(loop, flush_clients_idle, display);
}

Monitor *
monitor_for_unmanaged(Client *c)
{
	Monitor *m = xytomon(c->geometry.x + c->geometry.width / 2.0,
		c->geometry.y + c->geometry.height / 2.0);

	return m ? m : c->mon;
}

void
mapnotify(struct wl_listener *listener, void *data)
{
	/* Called when the surface is mapped, or ready to display on-screen. */
	Client *p = NULL;
	Client *w, *c = wl_container_of(listener, c, map);
#ifdef SOMEWM_BENCH
	bench_manage_start(c);
#endif
	Monitor *m;
	int i;
	lua_State *L;
	tag_t *tag;

	if (!c->surface_node) {
		c->surface_node = declare_node_create(c->mon, NODE_SURFACE, DECLARE_KIND_CLIENT, c);
		node_append(c->node, c->surface_node);
		Popup *popup;
		wl_list_for_each(popup, &popups, link)
			if (popup->popup->parent == client_surface(c))
				popup_node_attach(popup);
	}
	client_node_attach(c, c->mon);

	if (c->client_type == XDGShell) {
		LISTEN(&client_surface(c)->events.commit, &c->commit, commitnotify);
	}

	client_get_geometry(c, &c->geometry);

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
		client_array_push(&globalconf.clients, c);
	}

	client_update_layer(c);
	some_event_queue_class(&client_class, SIG_LIST);

	/* Handle unmanaged clients first: they skip the manage machinery */
	if (client_is_unmanaged(c)) {
		m = monitor_for_unmanaged(c);
		c->screen = luaA_screen_get_by_monitor(globalconf_get_lua_State(), m);
		client_node_attach(c, m);
		node_lower(c->node);
		ewmh_stacking_changed();
		/* Unmanaged (override_redirect) X11 surfaces bypass the window
		 * manager and must display above all managed windows. The
		 * declare pass draws them at the top of the overlay band
		 * (declare_unmanaged_clients); LyrBlock still covers them. */
		client_set_size(c, c->geometry.width, c->geometry.height);
		if (client_wants_focus(c)) {
			focusclient(c, 1);
			exclusive_focus = c;
		}
		goto unset_fullscreen;
	}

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
		else {
			property_update_xwayland_properties(c);
		}

		/* Wayland transient windows should be treated as dialogs.
		 * XDG shell doesn't have explicit window type hints like X11's _NET_WM_WINDOW_TYPE,
		 * so we infer dialog type from the transient_for relationship.
		 * This makes Lua's update_implicitly_floating() detect them as floating,
		 * allowing user placement code in request::manage to work correctly. */
		c->type = WINDOW_TYPE_DIALOG;
		L = globalconf_get_lua_State();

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
		node_lower(c->node);
		ewmh_stacking_changed();

		/* Both nodes must be attached before placing the transient above its owner. */
		L = globalconf_get_lua_State();
		luaA_object_push(L, c);
		client_set_transient_for(L, -1, p);
		lua_pop(L, 1);

		/* Emit property and manage signals for transient clients too.
		 * This is needed for Lua rules and placement code to work. */
		luaA_object_push(L, c);
		some_event_queue_signal0(L, -1, SIG_PROPERTY_X);
		some_event_queue_signal0(L, -1, SIG_PROPERTY_Y);
		some_event_queue_signal0(L, -1, SIG_PROPERTY_WIDTH);
		some_event_queue_signal0(L, -1, SIG_PROPERTY_HEIGHT);
		some_event_queue_signal0(L, -1, SIG_PROPERTY_GEOMETRY);
		luaA_object_emit_signal(L, -1, "property::type", 0);

		lua_pushstring(L, "new");
		lua_newtable(L);
		luaA_object_emit_signal(L, -3, "request::manage", 2);
		lua_pop(L, 1);

		/* The first frame that declares the client solves its surface
		 * box and sends the configure; a re-map re-sends the last one.
		 * Reset c->resize so that send is not gated by one setmon()
		 * queued. The configure goes out at the next idle, before the
		 * next poll cycle blocks. See schedule_flush_clients above for why
		 * this cannot run synchronously inside the map signal handler. */
		c->resize = 0;
		client_configure_to_box(c);
		schedule_flush_clients(dpy);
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
		else {
			property_update_xwayland_properties(c);
		}

		/* Initialize the window type after property fetch.
		 * For native Wayland clients, infer dialog-like float types from the XDG
		 * parent/size constraints so Lua can treat them as implicitly floating.
		 * For XWayland clients, keep the type established by X11 properties. */
		if (c->client_type == XDGShell)
			c->type = client_is_float_type(c) ? WINDOW_TYPE_DIALOG : WINDOW_TYPE_NORMAL;
		client_update_layer(c);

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
			if (tag->selected && tag->screen == target_screen) {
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
		if (!target_mon)
			target_mon = selmon;
		setmon(c, target_mon, 0);
		node_lower(c->node);
		ewmh_stacking_changed();

		/* Push client to Lua stack for signal emission */
		luaA_object_push(L, c);

		/* Emit property signals (matches AwesomeWM client_manage lines 2215-2228)
		 * These notify Lua code that initial client properties are set */
		some_event_queue_signal0(L, -1, SIG_PROPERTY_X);
		some_event_queue_signal0(L, -1, SIG_PROPERTY_Y);
		some_event_queue_signal0(L, -1, SIG_PROPERTY_WIDTH);
		some_event_queue_signal0(L, -1, SIG_PROPERTY_HEIGHT);
		luaA_object_emit_signal(L, -1, "property::window", 0);
		some_event_queue_signal0(L, -1, SIG_PROPERTY_GEOMETRY);
		luaA_object_emit_signal(L, -1, "property::size_hints_honor", 0);
		luaA_object_emit_signal(L, -1, "property::type", 0);

		/* Emit request::manage with context and hints (matches AwesomeWM line 2278)
		 * This is the modern AwesomeWM signal for client management */
		lua_pushstring(L, "new");  /* context */
		lua_newtable(L);            /* hints table (empty for now) */
		luaA_object_emit_signal(L, -3, "request::manage", 2);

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
			some_event_queue_signal(L, -3, SIG_REQUEST_ACTIVATE, 2);
		}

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

		/* The first frame that declares the client sends its configure
		 * (hook_configure); a re-map re-sends the last solved box. Reset
		 * c->resize so that send is not gated by one setmon() queued. */
		c->resize = 0;
		client_configure_to_box(c);

		/* Schedule a flush so the encoded configure leaves the kernel buffer
		 * at the next event-loop idle, before the loop blocks in poll(). The
		 * flush cannot run synchronously here because we are still inside the
		 * surface->events.map signal emit. See schedule_flush_clients above.
		 * The configure still hits the wire before
		 * the client could possibly composite a frame at the old geometry. */
		schedule_flush_clients(dpy);

	}
	printstatus();

	/* Ensure keyboard focus is delivered now that the surface is mapped.
	 * focusclient() may have been called earlier (from Lua rules) when the
	 * surface wasn't ready yet, so keyboard enter was skipped. Re-send it
	 * now. This fixes games and clients that appear focused but don't
	 * receive keyboard input. */
	if (globalconf.focus.client == c && client_surface(c)) {

		int ready;
		if (c->client_type == X11)
			ready = client_is_mapped(c);
		else
			ready = client_surface(c)->mapped;
		if (ready && seat->keyboard_state.focused_surface != client_surface(c)) {
			if (c->client_type == X11)
				wlr_xwayland_set_seat(xwayland, seat);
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

	some_event_queue_global(SIG_CLIENT_MAP);

	/* A newly mapped client has to reach the declare pass to be drawn at
	 * all. setmon() above usually marks on the way through arrange(), but
	 * it returns early when c->mon was already the target, which would
	 * leave the client undeclared until unrelated activity marked. Mapping
	 * also reorders the stack, which is not one output's fact. */
	declare_mark_all_dirty();
}

void
maximizenotify(struct wl_listener *listener, void *data)
{
	/* CSD maximize button, or xdg_toplevel.{set,unset}_maximized. Routes
	 * through the same Lua setter as the foreign-toplevel path, so a
	 * titlebar button and a tasklist click behave identically.
	 *
	 * set_maximized while fullscreen has no effect (xdg-shell.xml:1049). */
	Client *c = wl_container_of(listener, c, maximize);
	lua_State *L = globalconf_get_lua_State();
	bool before;

	if (!c->surface.xdg || !c->surface.xdg->toplevel)
		return;

	before = c->maximized;
	if (L && !c->fullscreen) {
		luaA_object_push(L, c);
		client_set_maximized(L, -1, c->surface.xdg->toplevel->requested.maximized);
		lua_pop(L, 1);
	}

	/* xdg-shell owes a configure for every request. When the state changed,
	 * client_configure_to_box() sends one carrying the new maximized flag
	 * and the new size together; acking here too would land first, with
	 * stale state. So only ack what we ignored or no-opped. */
	if (c->surface.xdg->initialized && before == (bool)c->maximized)
		wlr_xdg_surface_schedule_configure(c->surface.xdg);
}

void
minimizenotify(struct wl_listener *listener, void *data)
{
	/* CSD minimize button, or xdg_toplevel.set_minimized. xdg-shell has no
	 * unset_minimized (xdg-shell.xml:1132), so the request is always
	 * "minimize me" and unminimize stays a Lua-side concern. No configure
	 * is owed for it either. */
	Client *c = wl_container_of(listener, c, minimize);
	lua_State *L;

	if (!c->surface.xdg || !c->surface.xdg->toplevel)
		return;
	/* Nothing to hide before the client has committed a surface. */
	if (!c->surface.xdg->initialized)
		return;

	L = globalconf_get_lua_State();
	if (!L)
		return;
	luaA_object_push(L, c);
	client_set_minimized(L, -1, true);
	lua_pop(L, 1);
}

void
requestdecorationmode(struct wl_listener *listener, void *data)
{
	Client *c = wl_container_of(listener, c, set_decoration_mode);
	if (c->surface.xdg->initialized)
		wlr_xdg_toplevel_decoration_v1_set_mode(c->decoration,
				WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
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

/* --- render_client_hooks: how the reconciler reaches surfaces --- */

/* The drag icon's borrow owner slot: one seat, one icon at a time. */
static void *drag_render_owner;

static bool
handle_window(uint64_t handle, struct wlr_surface **surface_root, void ***owner)
{
	enum declare_kind kind;
	void *obj = declare_handle_get(handle, &kind);

	if (!obj)
		return false;
	switch (kind) {
	case DECLARE_KIND_CLIENT:
		*surface_root = client_has_surface((Client *)obj) ? client_surface((Client *)obj) : NULL;
		*owner = &((Client *)obj)->render_owner;
		return true;
	case DECLARE_KIND_LAYER:
		*surface_root = ((LayerSurface *)obj)->layer_surface->surface;
		*owner = &((LayerSurface *)obj)->render_owner;
		return true;
	case DECLARE_KIND_POPUP:
		*surface_root = ((Popup *)obj)->popup->base->surface;
		*owner = &((Popup *)obj)->render_owner;
		return true;
	case DECLARE_KIND_LOCK: {
		struct wlr_session_lock_surface_v1 *ls = obj;

		*surface_root = ls->surface;
		*owner = &((Monitor *)ls->output->data)->lock_render_owner;
		return true;
	}
	case DECLARE_KIND_DRAG:
		*surface_root = ((struct wlr_drag_icon *)obj)->surface;
		*owner = &drag_render_owner;
		return true;
	case DECLARE_KIND_CURSOR:
		/* The themed pointer uses an image leaf and has no surface to borrow. */
		if (obj != cursor_image.surface)
			return false;
		*surface_root = cursor_image.surface;
		*owner = &cursor_image.render_owner;
		return true;
	default:
		return false;
	}
}

static Client *
handle_client(uint64_t handle)
{
	enum declare_kind kind;
	Client *c = declare_handle_get(handle, &kind);

	return (c && kind == DECLARE_KIND_CLIENT) ? c : NULL;
}

static struct wlr_surface *
hook_resolve(void *data, uint64_t handle)
{
	struct wlr_surface *surface_root;
	void **owner;

	return handle_window(handle, &surface_root, &owner) ? surface_root : NULL;
}

/* Both hooks write the solved surface box and run the configure leg: the
 * size leg sends the state-batched configure, the position leg covers
 * X11's position-carrying re-send (position-only moves included,
 * client_set_size()) and the monitor-clamp clip, which is position-keyed.
 * The position arrives band-local and is stored in layout coordinates.
 * A layer surface is configured to its solved size, which is its first
 * configure too (declared once initialized); its position is kept
 * output-local for its popups. Popups have no C-driven configure. */
static LayerSurface *
handle_layer(uint64_t handle)
{
	enum declare_kind kind;
	LayerSurface *l = declare_handle_get(handle, &kind);

	return (l && kind == DECLARE_KIND_LAYER) ? l : NULL;
}

static void
hook_configure(void *data, uint64_t handle, int width, int height)
{
	Client *c = handle_client(handle);
	LayerSurface *l = handle_layer(handle);

	if (l) {
		if (l->layer_surface->initialized)
			wlr_layer_surface_v1_configure(l->layer_surface, width, height);
		return;
	}
	if (!c)
		return;
	c->surface_box.width = width;
	c->surface_box.height = height;
	/* A frame that followed the drawn size now holds it: the record goes
	 * before the configure, so the configure is not held back and sends
	 * that size. With a configure out, its commit decides. */
	if (c->client_type == XDGShell && client_surface(c)->mapped && !c->resize
			&& c->committed_width == width && c->committed_height == height)
		client_committed_update(c, true);
	client_configure_to_box(c);
}

static void
hook_clip(void *data, uint64_t handle, int x, int y, int width, int height)
{
	Client *c = handle_client(handle);
	struct wlr_box clip = {x, y, width, height};

	if (!c)
		return;
	c->surface_clip = clip;
	client_apply_surface_clip(c);
}

static struct render_surface_origin
hook_surface_origin(void *data, uint64_t handle)
{
	Client *c = handle_client(handle);

	return c ? c->surface_origin : (struct render_surface_origin){0};
}

static void
hook_corners(void *data, uint64_t handle, const float radii[4])
{
	Client *c = handle_client(handle);

	if (!c)
		return;
	memcpy(c->surface_radii, radii, sizeof(c->surface_radii));
	client_apply_surface_clip(c);
}

static void
hook_reposition(void *data, uint64_t handle, int x, int y)
{
	Client *c = handle_client(handle);
	LayerSurface *l = handle_layer(handle);

	if (l) {
		l->geom.x = x;
		l->geom.y = y;
		return;
	}
	if (!c || !c->mon)
		return;
	c->surface_box.x = c->mon->m.x + x;
	c->surface_box.y = c->mon->m.y + y;
	client_configure_to_box(c);
}

static void
hook_borrow(void *data, uint64_t handle, void *owner_token)
{
	struct wlr_surface *surface_root;
	void **owner;

	if (handle_window(handle, &surface_root, &owner))
		*owner = owner_token;
}

static bool
hook_release(void *data, uint64_t handle, void *owner_token)
{
	struct wlr_surface *surface_root;
	void **owner;

	if (!handle_window(handle, &surface_root, &owner))
		return false;
	/* A migrated handle can only be released by its current owner. */
	if (*owner != owner_token)
		return false;
	*owner = NULL;
	return true;
}

static void hook_sample(void *, struct wlr_surface *, struct render_box, float);
static void hook_drawn(void *, uint64_t, struct wlr_surface *);
static bool hook_skip(void *, uint64_t, bool, bool);

void
window_setup_render_hooks(void)
{
	static const struct render_client_hooks hooks = {
		.resolve = hook_resolve,
        .sample = hook_sample,
        .drawn = hook_drawn,
        .skip = hook_skip,
		.configure = hook_configure,
		.borrow = hook_borrow,
		.release = hook_release,
		.reposition = hook_reposition,
		.clip = hook_clip,
		.surface_origin = hook_surface_origin,
		.corners = hook_corners,
	};

	wl_list_init(&popups);
	declare_set_client_hooks(&hooks);
}

bool
client_clamps_to_monitor(Client *c)
{
	return c->mon
		&& !client_is_unmanaged(c)
		&& !some_client_get_floating(c)
		&& client_layout_clips_offscreen(c);
}

/* The configure-client-to-box seam: the client-facing half of geometry
 * application. Sends the state-batched configure for the surface box Clay
 * solved (c->surface_box, written by the render hooks) and clips the
 * surface to it, but never touches the frame somewm draws around the
 * client, which the reconciler owns. Nothing is sent before the first
 * frame declares the client: the size is Clay's to decide. Paths that force
 * a configure re-send (c->resize = 0, then a re-apply) call this directly. */
void
client_configure_to_box(Client *c)
{
	struct wlr_box box = c->surface_box;

	if (!client_is_mapped(c)
			|| box.width <= 0 || box.height <= 0)
		return;

	/* The bounds are the workarea, the most a client may take on its
	 * own, never the box it drew: GTK sizes a toplevel within its bounds
	 * whenever it lays out without a configured size, so bounds taken
	 * from a client's own commit hold it at that size for good. */
	if (c->mon)
		client_set_bounds(c, c->mon->w.width, c->mon->w.height);

	/* CRITICAL: Only send configure if there's no pending resize waiting
	 * for client commit. Without this check, we flood the client with
	 * configure events on every refresh cycle, which crashes Firefox and
	 * other clients that can't handle rapid configure floods. A client
	 * whose frame follows the size it drew is never sent its old box. */
	if (!c->resize && !(c->follows_commit && c->committed_width)) {
		/* Sync xdg-shell fullscreen state with c->fullscreen so the client
		 * knows it is fullscreen. Done here (not in client_set_fullscreen)
		 * so it batches into the same configure as the size change. */
		if (c->client_type == XDGShell && c->surface.xdg && c->surface.xdg->toplevel
				&& c->surface.xdg->toplevel->scheduled.fullscreen != c->fullscreen)
			client_set_fullscreen_internal(c, c->fullscreen);
		else if (c->client_type == X11 && c->surface.xwayland
				&& c->surface.xwayland->fullscreen != c->fullscreen)
			client_set_fullscreen_internal(c, c->fullscreen);
		/* Same for maximized: GTK and Chromium draw their own titlebar
		 * button from it, and it must arrive with the matching size. */
		if (c->client_type == XDGShell && c->surface.xdg && c->surface.xdg->toplevel
				&& c->surface.xdg->toplevel->scheduled.maximized != !!c->maximized)
			wlr_xdg_toplevel_set_maximized(c->surface.xdg->toplevel, !!c->maximized);
		c->resize = client_set_size(c, box.width, box.height);
	}

	client_apply_surface_clip(c);
}

/* Translate the tree's solved clip using the current buffer origin.
 * An origin-only commit changes no layout size and sends no configure. */
static void
client_apply_surface_clip(Client *c)
{
	struct wlr_box clip = { 0, 0, c->surface_box.width, c->surface_box.height };

	if (!client_is_mapped(c)
			|| clip.width <= 0 || clip.height <= 0)
		return;

	/* The clip is the solved box in surface coordinates: an oversized
	 * buffer stays off the chrome. */
	if (!client_is_x11(c))
	{
		clip.x = c->surface.xdg->geometry.x;
		clip.y = c->surface.xdg->geometry.y;
	}

	if (c->surface_clip.width) {
		struct wlr_box crop = c->surface_clip;
		if (c->client_type == XDGShell) {
			crop.x += c->surface.xdg->geometry.x;
			crop.y += c->surface.xdg->geometry.y;
		}
		if (!wlr_box_intersection(&clip, &clip, &crop))
			clip = crop;
	}

	c->draw_clip = clip;
}

/* A client that acknowledged its size and committed another is sent that
 * size again: ghostty draws its old size once after a scale change and
 * then the next size it is sent, a terminal rounds to whole cells. At most
 * five re-sends with exponential backoff (250ms, 500ms, 1s, 2s, 4s) while
 * the committed size stays the same, then the client is drawn at the size
 * it committed. A timer sends them, since an unfocused ghostty commits
 * only when it is configured. */
#define CONFIGURE_RETRIES 5
#define CONFIGURE_RETRY_MS 250

static int64_t
monotonic_msec(void)
{
	struct timespec now;

	clock_gettime(CLOCK_MONOTONIC, &now);
	return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static int
configure_retry(void *data)
{
	Client *c = data;

	if (!c->surface.xdg)
		return 0;

	struct wlr_xdg_toplevel_state *acked = &c->surface.xdg->toplevel->current;

	if (!client_surface(c)->mapped || c->resize || !c->committed_width
			|| c->follows_commit || c->configure_retries >= CONFIGURE_RETRIES
			|| c->surface_box.width != acked->width
			|| c->surface_box.height != acked->height)
		return 0;
	c->configure_retries++;
	c->configure_retry_msec = monotonic_msec();
	c->resize = wlr_xdg_toplevel_set_size(c->surface.xdg->toplevel,
		acked->width, acked->height);
	return 0;
}

static void
configure_retry_arm(Client *c)
{
	int64_t backoff, wait;

	if (!c->committed_width || c->configure_retries >= CONFIGURE_RETRIES)
		return;
	if (!c->configure_retry)
		c->configure_retry = wl_event_loop_add_timer(some_get_event_loop(),
			configure_retry, c);
	backoff = (int64_t)CONFIGURE_RETRY_MS << c->configure_retries;
	wait = c->configure_retry_msec + backoff - monotonic_msec();
	wl_event_source_timer_update(c->configure_retry, wait > 1 ? (int)wait : 1);
}

void
resize(Client *c, struct wlr_box geo, int interact)
{
	struct wlr_box *bbox;

	if (!c->mon || !client_surface(c)->mapped)
		return;

	struct wlr_box old_geometry = c->geometry;

	bbox = interact ? &sgeom : &c->mon->w;

	client_set_bounds(c, c->mon->w.width, c->mon->w.height);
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

	if (!AREA_EQUAL(old_geometry, c->geometry)) xwayland_geometry_authored(c);

	/* The new box lands through the declare pass: the reconciler moves the
	 * frame and runs the configure leg when the solved box changed. */
	if (c->mon->declare)
		declare_output_mark_dirty(c->mon->declare);

	/* Queue per-instance geometry signals so every C-side geometry change
	 * reaches Lua subscribers the same way Lua-side client_resize_do does
	 * (objects/client.c:2693-2713). Without this, paths like the xdg-shell
	 * request_fullscreen handler mutate c->geometry silently from Lua's
	 * perspective. AREA_EQUAL/per-field guards mirror the Lua block. */
	lua_State *L = globalconf_get_lua_State();
	if (L && !AREA_EQUAL(old_geometry, c->geometry)) {
		luaA_object_push(L, c);
		some_event_queue_signal0(L, -1, SIG_PROPERTY_GEOMETRY);
		if (old_geometry.x != c->geometry.x || old_geometry.y != c->geometry.y) {
			some_event_queue_signal0(L, -1, SIG_PROPERTY_POSITION);
			if (old_geometry.x != c->geometry.x)
				some_event_queue_signal0(L, -1, SIG_PROPERTY_X);
			if (old_geometry.y != c->geometry.y)
				some_event_queue_signal0(L, -1, SIG_PROPERTY_Y);
		}
		if (old_geometry.width != c->geometry.width || old_geometry.height != c->geometry.height) {
			some_event_queue_signal0(L, -1, SIG_PROPERTY_SIZE);
			if (old_geometry.width != c->geometry.width)
				some_event_queue_signal0(L, -1, SIG_PROPERTY_WIDTH);
			if (old_geometry.height != c->geometry.height)
				some_event_queue_signal0(L, -1, SIG_PROPERTY_HEIGHT);
		}
		lua_pop(L, 1);
	}

	/* Class-level signal for class-wide observers (different name). */
	some_event_queue_global(SIG_CLIENT_PROPERTY_GEOMETRY);
}

void
setfullscreen(Client *c, int fullscreen)
{
	int was_fullscreen = c->fullscreen;

	c->fullscreen = fullscreen;
	client_update_layer(c);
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

	/* Only on the edge: wlroots does not dedupe, so an unconditional call
	 * would send a fullscreen configure to every client setmon() touches. */
	if (was_fullscreen != fullscreen)
		client_set_fullscreen_internal(c, fullscreen);

	/* c->prev is the pre-fullscreen restore point: capture only on the
	 * non-FS -> FS edge, consume only on FS -> non-FS. setmon() and
	 * fullscreennotify() both re-call with the current value, and running
	 * either edge on a no-op corrupts the memento. */
	if (fullscreen) {
		if (!was_fullscreen)
			c->prev = c->geometry;
		resize(c, c->mon->m, 0);
	} else if (was_fullscreen) {
		/* restore previous size instead of arrange for floating windows since
		 * client positions are set by the user and cannot be recalculated */
		resize(c, c->prev, 0);
	}
	/* Emit per-client property::fullscreen so Lua handlers run
	 * (update_implicitly_floating, arrange_prop_nf) before arrange */
	lua_State *L = globalconf_get_lua_State();
	if (L) {
		luaA_object_push(L, c);
		luaA_object_emit_signal(L, -1, "property::fullscreen", 0);
		lua_pop(L, 1);
	}

	arrange(c->mon);
	printstatus();
}

void
client_node_attach(Client *c, Monitor *m)
{
	if (!c->node)
		return;
	c->node->hidden = c->minimized || c->hidden;
	struct node *parent = c->screen && c->screen->node
		? c->screen->node : declare_node_root(m);
	if (c->node->parent != parent)
		node_append(parent, c->node);
	for (int bar = 0; bar < CLIENT_TITLEBAR_COUNT; bar++) {
		drawable_t *d = c->titlebar[bar].drawable;
		if (d && d->node && d->node->parent != c->node)
			node_append(c->node, d->node);
	}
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
	/* c->prev belongs to setfullscreen(); do not write it here. */

	/* Update c->screen to match c->mon for Lua property access */
	c->screen = luaA_screen_get_by_monitor(L, m);
	client_node_attach(c, m);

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

	/* The draw hooks update surface output membership. */
	if (oldmon)
		arrange(oldmon);
	if (m) {
		/* Make sure window actually overlaps with the monitor */
		resize(c, c->geometry, 0);
		/* Tags managed by Lua/arrays, no c->tags assignment needed */
		/* Mark that client visibility needs refresh when moving monitors */
		client_visibility_changed();
		setfullscreen(c, c->fullscreen); /* This will call arrange(c->mon) */
		/* Note: setfloating() removed - Lua manages floating state via property system */
	}
	/* Note: focusclient() removed - Lua handles focus via request::activate signals */
}

static void
client_clear_surface_focus(Client *c)
{
	struct wlr_surface *surface = client_has_surface(c) ? client_surface(c) : NULL;
	Client *kfc = NULL;
	Client *pfc = NULL;

	if (seat && seat->keyboard_state.focused_surface
			&& (seat->keyboard_state.focused_surface == surface
				|| (toplevel_from_wlr_surface(
						seat->keyboard_state.focused_surface,
						&kfc, NULL) >= 0 && kfc == c)))
		wlr_seat_keyboard_clear_focus(seat);

	if (seat && seat->pointer_state.focused_surface
			&& (seat->pointer_state.focused_surface == surface
				|| (toplevel_from_wlr_surface(
						seat->pointer_state.focused_surface,
						&pfc, NULL) >= 0 && pfc == c)))
		wlr_seat_pointer_notify_clear_focus(seat);
}

static void
client_finish_unmap(Client *c, bool detach)
{
	if (detach) {
		/* Remove listeners before client_node_destroy() clears c->surface_node,
		 * which client_remove_all_listeners() checks to unlink c->commit. */
		client_remove_all_listeners(c);
		if (c->surface.xdg)
			c->surface.xdg->data = NULL;
	} else if (c->client_type == XDGShell) {
		wl_list_remove(&c->commit.link);
	}

	client_node_destroy(c);

	if (c == exclusive_focus) {
		exclusive_focus = NULL;
		focus_restore(c->mon ? c->mon : selmon);
	}

	printstatus();
	motionnotify(0, NULL, 0, 0, 0, 0);
}

void
client_detach_xdg(Client *c)
{
	if (!c || c->client_type != XDGShell)
		return;

	client_clear_surface_focus(c);

	if (c->surface.xdg) {
		struct wlr_xdg_popup *popup, *tmp;
		wl_list_for_each_safe(popup, tmp, &c->surface.xdg->popups, link)
			wlr_xdg_popup_destroy(popup);
	}

	client_finish_unmap(c, true);
}

void
unmapnotify(struct wl_listener *listener, void *data)
{
	/* Called when the surface is unmapped, and should no longer be shown. */
	Client *c = wl_container_of(listener, c, unmap);

	if (!c->node) {
		return;
	}

	/* Safety: If Lua destroyed during cleanup, skip Lua-dependent operations */
	if (!globalconf_L) {
		client_node_destroy(c);
		return;
	}

	declare_client_close_capture(c, client_has_surface(c) ? client_surface(c) : NULL, false);

	some_event_queue_global(SIG_CLIENT_UNMAP);

	client_destroy_toplevel_handle(c);

	/* Clear seat focus before client_unmanage() runs Lua focus restoration.
	 * The XDG surface is already uninitialized when unmapnotify fires, so
	 * wlr_xdg_toplevel_set_activated() on the old focused surface would assert. */
	client_clear_surface_focus(c);

	if (client_is_unmanaged(c)) {
		if (globalconf.focus.client == c) {
			globalconf.focus.client = NULL;
			globalconf.focus.need_update = true;
		}
	} else {
		/* AwesomeWM pattern: call client_unmanage() from unmapnotify.
		 * This emits request::unmanage while c->screen is still valid,
		 * allowing Lua's check_focus_delayed to restore focus properly.
		 * It also calls client_unfocus() while the client is still focused,
		 * which is what emits "unfocus" + property::active=false.
		 * destroynotify() will see client already removed from array and skip. */
		client_unmanage(c, CLIENT_UNMANAGE_UNMAP);
		if (c->client_type == X11)
			wl_list_insert(&unmapped_clients, &c->unmapped_link);
	}

	client_finish_unmap(c, false);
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

	if (c == globalconf.focus.client)
		printstatus();

	if (c->toplevel_handle) {
		const char *title = client_get_title(c);
		if (title)
			wlr_foreign_toplevel_handle_v1_set_title(c->toplevel_handle, title);
	}
}

struct surface_output {
    Monitor *output;
    uint64_t generation;
    pixman_region32_t damage;
    struct render_box box;
    bool entered;
    struct wl_list link;
};

struct tracked_surface {
    struct wlr_surface *surface;
    struct wl_listener commit, unmap, destroy;
    struct wl_list outputs, link;
};

static struct wl_list tracked_surfaces = {&tracked_surfaces, &tracked_surfaces};

/* Every commit's damage is kept until each output samples the surface:
 * a client may commit twice before the next output frame. */
static void surface_committed(struct wl_listener *listener, void *data)
{
    struct tracked_surface *t = wl_container_of(listener, t, commit);
    pixman_region32_t damage;
    pixman_region32_init(&damage);
    wlr_surface_get_effective_damage(t->surface, &damage);
    struct surface_output *s;
    wl_list_for_each(s, &t->outputs, link)
        pixman_region32_union(&s->damage, &s->damage, &damage);
    pixman_region32_fini(&damage);
    Monitor *m;
    wl_list_for_each(m, &mons, link)
        if (m->wlr_output->enabled) wlr_output_schedule_frame(m->wlr_output);
}

static void surface_unmapped(struct wl_listener *listener, void *data)
{
    struct tracked_surface *t = wl_container_of(listener, t, unmap);
    if (!globalconf_L) return;
    struct wlr_subsurface *sub = wlr_subsurface_try_from_wlr_surface(t->surface);
    if (!sub) return;
    struct wlr_surface *root = wlr_surface_get_root_surface(t->surface);
    if (!root || !root->mapped) return;
    foreach(item, globalconf.clients) {
        Client *c = *item;
        if (client_has_surface(c) && client_surface(c) == root) {
            declare_client_close_capture(c, t->surface, true);
            break;
        }
    }
}

static void surface_destroyed(struct wl_listener *listener, void *data)
{
    struct tracked_surface *t = wl_container_of(listener, t, destroy);
    struct surface_output *s, *tmp;
    wl_list_for_each_safe(s, tmp, &t->outputs, link) {
        monitor_damage_device(s->output, s->box);
        wl_list_remove(&s->link);
        pixman_region32_fini(&s->damage);
        free(s);
    }
    wl_list_remove(&t->link);
    wl_list_remove(&t->commit.link);
    wl_list_remove(&t->unmap.link);
    wl_list_remove(&t->destroy.link);
    free(t);
}

static void surface_created(struct wl_listener *listener, void *data)
{
    struct tracked_surface *t = ecalloc(1, sizeof(*t));
    t->surface = data;
    wl_list_init(&t->outputs);
    wl_list_insert(&tracked_surfaces, &t->link);
    LISTEN(&t->surface->events.commit, &t->commit, surface_committed);
    LISTEN(&t->surface->events.unmap, &t->unmap, surface_unmapped);
    LISTEN(&t->surface->events.destroy, &t->destroy, surface_destroyed);
}

static struct wl_listener surface_created_listener = {.notify = surface_created};
static struct wl_listener compositor_destroy_listener;

static void compositor_destroyed(struct wl_listener *listener, void *data)
{
    wl_list_remove(&surface_created_listener.link);
    wl_list_remove(&compositor_destroy_listener.link);
}

void window_track_surfaces(void)
{
    compositor_destroy_listener.notify = compositor_destroyed;
    wl_signal_add(&compositor->events.new_surface, &surface_created_listener);
    wl_signal_add(&compositor->events.destroy, &compositor_destroy_listener);
}

/* The mapped client whose toplevel surface this is. Subsurfaces and
 * popups return NULL. */
static Client *surface_toplevel_client(struct wlr_surface *surface)
{
    Client *c = NULL;
    toplevel_from_wlr_surface(surface, &c, NULL);
    return c && client_surface(c) == surface && client_is_mapped(c) ? c : NULL;
}

static struct surface_output *surface_output_get(struct wlr_surface *surface,
        Monitor *m, bool create)
{
    struct tracked_surface *t;
    wl_list_for_each(t, &tracked_surfaces, link) {
        if (t->surface != surface) continue;
        struct surface_output *s;
        wl_list_for_each(s, &t->outputs, link)
            if (s->output == m) return s;
        if (!create) return NULL;
        /* The first output to sample a toplevel wakes it. declare_output_frame()
         * samples in the same call that reconciles, so the wake and a new size
         * leave in one configure. */
        Client *c;
        if (wl_list_empty(&t->outputs) && (c = surface_toplevel_client(surface)))
            client_set_suspended(c, false);
        s = ecalloc(1, sizeof(*s));
        s->output = m;
        pixman_region32_init(&s->damage);
        wl_list_insert(&t->outputs, &s->link);
        return s;
    }
    return NULL;
}

static void hook_sample(void *data, struct wlr_surface *surface,
        struct render_box box, float scale)
{
    Monitor *m = data;
    if (!m) return;
    struct surface_output *s = surface_output_get(surface, m, true);
    if (!s) return;
    s->generation = m->sample_generation;
    if (!s->entered || memcmp(&s->box, &box, sizeof(box))) {
        monitor_damage_device(m, s->box);
        monitor_damage_device(m, box);
    } else {
        int count;
        pixman_box32_t *rects = pixman_region32_rectangles(&s->damage, &count);
        for (int i = 0; i < count; i++) {
            struct render_box b = {box.x + rects[i].x1 * scale - 1,
                box.y + rects[i].y1 * scale - 1,
                (rects[i].x2 - rects[i].x1) * scale + 2,
                (rects[i].y2 - rects[i].y1) * scale + 2};
            monitor_damage_device(m, b);
        }
    }
    pixman_region32_clear(&s->damage);
    s->box = box;
}

/* The scale a surface is told after its outputs change: the largest scale
 * among the outputs it has entered, never below 1, as wlr_scene sent it.
 * A client told 0.8 may draw 0.8 of its configured size with no viewport. */
static void surface_scale_update(struct wlr_surface *surface)
{
    struct tracked_surface *t;
    wl_list_for_each(t, &tracked_surfaces, link) {
        if (t->surface != surface) continue;
        float scale = 1;
        struct surface_output *s;
        wl_list_for_each(s, &t->outputs, link)
            if (s->entered && s->output->wlr_output->scale > scale)
                scale = s->output->wlr_output->scale;
        client_set_scale(surface, scale);
        return;
    }
}

static void hook_drawn(void *data, uint64_t handle, struct wlr_surface *surface)
{
    Monitor *m = data;
    if (!m) return;
    struct surface_output *s = surface_output_get(surface, m, true);
    if (!s) return;
    if (!s->entered) {
        wlr_surface_send_enter(surface, m->wlr_output);
        s->entered = true;
        surface_scale_update(surface);
    }
    wlr_presentation_surface_textured_on_output(surface, m->wlr_output);
}

void window_surface_sweep(Monitor *m, bool remove_all)
{
    struct tracked_surface *t;
    wl_list_for_each(t, &tracked_surfaces, link) {
        struct surface_output *s, *tmp;
        wl_list_for_each_safe(s, tmp, &t->outputs, link) {
            if (s->output != m || (!remove_all && s->generation == m->sample_generation)) continue;
            bool entered = s->entered;
            if (entered) wlr_surface_send_leave(t->surface, m->wlr_output);
            monitor_damage_device(m, s->box);
            wl_list_remove(&s->link);
            pixman_region32_fini(&s->damage);
            free(s);
            if (entered) surface_scale_update(t->surface);
            /* A hidden client no output samples is suspended. A disabled
             * output, a locked session or a move between outputs leaves a
             * visible client awake. */
            Client *c;
            if (wl_list_empty(&t->outputs) && (c = surface_toplevel_client(t->surface))
                    && !client_isvisible(c))
                client_set_suspended(c, true);
        }
    }
    if (remove_all && globalconf_L) some_recompute_idle_inhibit();
}

void window_surface_frame_done(Monitor *m, const struct timespec *now)
{
    struct tracked_surface *t;
    wl_list_for_each(t, &tracked_surfaces, link) {
        struct surface_output *s = surface_output_get(t->surface, m, false);
        if (s && s->generation == m->sample_generation)
            wlr_surface_send_frame_done(t->surface, now);
    }
}

bool window_surface_visible(struct wlr_surface *surface)
{
    if (!surface->mapped) return false;
    struct tracked_surface *t;
    wl_list_for_each(t, &tracked_surfaces, link) {
        if (t->surface != surface) continue;
        struct surface_output *s;
        wl_list_for_each(s, &t->outputs, link)
            if (s->generation == s->output->sample_generation
                    && s->output->wlr_output->enabled) return true;
    }
    return false;
}

static bool hook_skip(void *data, uint64_t handle, bool skip_cursor, bool wallpaper)
{
    enum declare_kind kind = 0;
    if (!declare_handle_get(handle, &kind))
        return false;
    return (skip_cursor && kind == DECLARE_KIND_CURSOR)
        || (wallpaper && kind == DECLARE_KIND_WALLPAPER);
}
