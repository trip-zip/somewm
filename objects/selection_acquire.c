/*
 * selection_acquire.c - selection ownership acquisition
 *
 * Copyright 2019 Uli Schlachter <psychon@znc.in>
 * Copyright 2024 somewm contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License along
 * with this program; if not, write to the Free Software Foundation, Inc.,
 * 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.
 *
 */

#include "objects/selection_acquire.h"
#include "objects/selection_transfer.h"
#include "luaa.h"
#include "common/luaobject.h"
#include "common/lualib.h"
#include "globalconf.h"
#include "somewm_api.h"

#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <xcb/xcb.h>
#include <wlr/types/wlr_seat.h>
#include <wlr/types/wlr_data_device.h>
#include <wlr/types/wlr_primary_selection.h>
#include <wayland-server-core.h>

/* Access global compositor state from somewm.c */
extern struct wlr_seat *seat;
extern struct wl_display *dpy;

#define REGISTRY_ACQUIRE_TABLE_INDEX "somewm_selection_acquires"

typedef enum {
    SELECTION_CLIPBOARD,
    SELECTION_PRIMARY
} selection_type_t;

/* Forward declaration */
typedef struct selection_acquire_t selection_acquire_t;

/* Custom data source that calls back to Lua */
struct lua_data_source {
    struct wlr_data_source base;
    selection_acquire_t *acquire;
};

/* Custom primary selection source that calls back to Lua */
struct lua_primary_source {
    struct wlr_primary_selection_source base;
    selection_acquire_t *acquire;
};

struct selection_acquire_t
{
    LUA_OBJECT_HEADER
    /** Lua registry reference to keep object alive */
    int ref;
    /** Which selection: CLIPBOARD or PRIMARY */
    selection_type_t selection_type;
    /** Our data source (for CLIPBOARD) */
    struct lua_data_source *source;
    /** Our primary source (for PRIMARY) */
    struct lua_primary_source *primary_source;
    /** Listener for source destroy */
    struct wl_listener destroy;
    /** Pending idle that emits "release" */
    struct wl_event_source *release_idle;
    /** Whether we still own the selection */
    bool active;
};

static lua_class_t selection_acquire_class;
LUA_OBJECT_FUNCS(selection_acquire_class, selection_acquire_t, selection_acquire)

/** Handle X11 selection clear event.
 * \param ev The event.
 */
void
selection_handle_selectionclear(xcb_selection_clear_event_t *ev)
{
    /* X11-only: Handles SelectionClear events.
     * Wayland uses wlr_data_source destroy signal instead. */
    (void)ev;
}

/** Handle X11 selection request event.
 * \param ev The event.
 */
void
selection_handle_selectionrequest(xcb_selection_request_event_t *ev)
{
    /* X11-only: Handles SelectionRequest events.
     * Wayland selection transfer is handled via wlr_data_source_impl. */
    (void)ev;
}

/** Push an acquire from its tracking table.
 * Selection objects are not in the object registry, so luaA_object_push cannot
 * find them.
 * \return false, with nothing pushed, if the acquire holds no ref.
 */
static bool
selection_acquire_push(lua_State *L, selection_acquire_t *acquire)
{
    if (acquire->ref == LUA_NOREF)
        return false;
    lua_pushliteral(L, REGISTRY_ACQUIRE_TABLE_INDEX);
    lua_rawget(L, LUA_REGISTRYINDEX);
    lua_rawgeti(L, -1, acquire->ref);
    lua_remove(L, -2);
    return true;
}

static void
selection_acquire_unref(lua_State *L, selection_acquire_t *acquire)
{
    if (acquire->ref == LUA_NOREF)
        return;
    lua_pushliteral(L, REGISTRY_ACQUIRE_TABLE_INDEX);
    lua_rawget(L, LUA_REGISTRYINDEX);
    luaL_unref(L, -1, acquire->ref);
    lua_pop(L, 1);
    acquire->ref = LUA_NOREF;
}

/** Emit "request" with the target and a new transfer that owns fd. */
static void
selection_acquire_request(selection_acquire_t *acquire, const char *mime_type, int fd)
{
    lua_State *L;
    int top;

    if (!acquire || !acquire->active) {
        close(fd);
        return;
    }

    L = globalconf_get_lua_State();
    top = lua_gettop(L);

    if (!selection_acquire_push(L, acquire)) {
        close(fd);
        return;
    }
    selection_transfer_create(L, mime_type, fd);
    lua_pushstring(L, mime_type);
    lua_pushvalue(L, -2);
    luaA_object_emit_signal(L, -4, "request", 2);

    lua_settop(L, top);
}

/* Data source implementation */
static void
lua_data_source_send(struct wlr_data_source *wlr_source, const char *mime_type, int fd)
{
    struct lua_data_source *source = wl_container_of(wlr_source, source, base);
    selection_acquire_request(source->acquire, mime_type, fd);
}

static void
lua_data_source_destroy(struct wlr_data_source *wlr_source)
{
    struct lua_data_source *source = wl_container_of(wlr_source, source, base);
    /* Just free the source, acquire handles cleanup via listener */
    free(source);
}

static const struct wlr_data_source_impl lua_data_source_impl = {
    .send = lua_data_source_send,
    .destroy = lua_data_source_destroy,
};

/* Primary selection source implementation */
static void
lua_primary_source_send(struct wlr_primary_selection_source *wlr_source,
                        const char *mime_type, int fd)
{
    struct lua_primary_source *source = wl_container_of(wlr_source, source, base);
    selection_acquire_request(source->acquire, mime_type, fd);
}

static void
lua_primary_source_destroy(struct wlr_primary_selection_source *wlr_source)
{
    struct lua_primary_source *source = wl_container_of(wlr_source, source, base);
    free(source);
}

static const struct wlr_primary_selection_source_impl lua_primary_source_impl = {
    .send = lua_primary_source_send,
    .destroy = lua_primary_source_destroy,
};

/** Unlink the destroy listener from the source's signal.
 * Safe on an acquire that never owned a source: the link is initialised empty.
 */
static void
selection_acquire_disconnect(selection_acquire_t *acquire)
{
    if (!wl_list_empty(&acquire->destroy.link)) {
        wl_list_remove(&acquire->destroy.link);
        wl_list_init(&acquire->destroy.link);
    }
}

/** Drop the seat's reference to this acquire's source, if it still holds one.
 * wlroots destroys the source, which is what frees it.
 */
static void
selection_acquire_clear_seat(selection_acquire_t *acquire)
{
    if (!seat)
        return;

    if (acquire->selection_type == SELECTION_CLIPBOARD) {
        if (acquire->source && seat->selection_source == &acquire->source->base)
            wlr_seat_set_selection(seat, NULL, wl_display_get_serial(dpy));
    } else {
        if (acquire->primary_source
                && seat->primary_selection_source == &acquire->primary_source->base)
            wlr_seat_set_primary_selection(seat, NULL, wl_display_get_serial(dpy));
    }
}

static void
selection_acquire_release_idle(void *data)
{
    selection_acquire_t *acquire = data;
    lua_State *L = globalconf_get_lua_State();

    /* libwayland removes an idle source after it runs. */
    acquire->release_idle = NULL;

    if (!selection_acquire_push(L, acquire))
        return;
    luaA_object_emit_signal(L, -1, "release", 0);
    lua_pop(L, 1);
    selection_acquire_unref(L, acquire);
}

static void
selection_acquire_remove_idle(selection_acquire_t *acquire)
{
    if (acquire->release_idle) {
        wl_event_source_remove(acquire->release_idle);
        acquire->release_idle = NULL;
    }
}

/** Handle source destroy (we lost ownership).
 * wlroots runs this from inside wlr_seat_set_selection while the seat still
 * points at the source, so "release" waits for an idle callback: a handler
 * that acquires again here would re-enter wlr_seat_set_selection on the
 * source being destroyed. The ref stays until the idle has emitted.
 */
static void
handle_source_destroy(struct wl_listener *listener, void *data)
{
    selection_acquire_t *acquire = wl_container_of(listener, acquire, destroy);

    selection_acquire_disconnect(acquire);
    acquire->source = NULL;
    acquire->primary_source = NULL;

    if (!acquire->active)
        return;
    acquire->active = false;

    if (acquire->ref != LUA_NOREF && !acquire->release_idle)
        acquire->release_idle = wl_event_loop_add_idle(some_get_event_loop(),
                selection_acquire_release_idle, acquire);
}

/** Release selection ownership.
 * \param L The Lua VM state.
 * \return The number of elements pushed on stack.
 */
static int
luaA_selection_acquire_release(lua_State *L)
{
    selection_acquire_t *acquire = luaA_checkudata(L, 1, &selection_acquire_class);

    if (!acquire->active)
        return 0;

    /* Clearing the selection triggers our destroy listener */
    selection_acquire_clear_seat(acquire);

    return 0;
}

/** Mark the acquire at the top of the stack active and reference it.
 * Runs before wlr_seat_set_selection, which emits set_selection before it
 * returns: a watcher handler that acquires again from there destroys this
 * source, and handle_source_destroy must see an active acquire with a ref.
 */
static void
selection_acquire_take(lua_State *L, selection_acquire_t *acquire)
{
    acquire->active = true;
    lua_pushliteral(L, REGISTRY_ACQUIRE_TABLE_INDEX);
    lua_rawget(L, LUA_REGISTRYINDEX);
    lua_pushvalue(L, -2);
    acquire->ref = luaL_ref(L, -2);
    lua_pop(L, 1);
}

/** Create a new selection acquire object.
 * \param L The Lua VM state.
 * \return The number of elements pushed on the stack.
 *
 * Usage: selection.acquire{selection="CLIPBOARD", mime_types={"text/plain", "text/html"}}
 */
static int
luaA_selection_acquire_new(lua_State *L)
{
    selection_acquire_t *acquire;
    const char *selection_name = "CLIPBOARD";

    /* Parse arguments */
    luaA_checktable(L, 2);

    lua_getfield(L, 2, "selection");
    if (!lua_isnil(L, -1))
        selection_name = luaL_checkstring(L, -1);
    lua_pop(L, 1);

    /* Create the acquire object */
    acquire = selection_acquire_new(L);
    acquire->ref = LUA_NOREF;
    wl_list_init(&acquire->destroy.link);

    /* Determine selection type */
    if (strcasecmp(selection_name, "PRIMARY") == 0) {
        acquire->selection_type = SELECTION_PRIMARY;
    } else {
        acquire->selection_type = SELECTION_CLIPBOARD;
    }

    if (!seat) {
        return 1; /* Return inactive acquire object */
    }

    /* Get MIME types from argument table */
    lua_getfield(L, 2, "mime_types");

    if (acquire->selection_type == SELECTION_CLIPBOARD) {
        /* Create data source */
        struct lua_data_source *source = calloc(1, sizeof(*source));
        if (!source) {
            lua_pop(L, 1);
            return 1;
        }

        wlr_data_source_init(&source->base, &lua_data_source_impl);
        source->acquire = acquire;
        acquire->source = source;

        /* Add MIME types */
        if (lua_istable(L, -1)) {
            lua_pushnil(L);
            while (lua_next(L, -2) != 0) {
                if (lua_isstring(L, -1)) {
                    const char *mime = lua_tostring(L, -1);
                    char **p = wl_array_add(&source->base.mime_types, sizeof(*p));
                    if (p)
                        *p = strdup(mime);
                }
                lua_pop(L, 1);
            }
        } else {
            /* Default to text/plain if no MIME types specified */
            char **p = wl_array_add(&source->base.mime_types, sizeof(*p));
            if (p)
                *p = strdup("text/plain");
        }
        lua_pop(L, 1); /* pop mime_types */

        /* Listen for destroy */
        acquire->destroy.notify = handle_source_destroy;
        wl_signal_add(&source->base.events.destroy, &acquire->destroy);

        selection_acquire_take(L, acquire);
        wlr_seat_set_selection(seat, &source->base,
                               wl_display_get_serial(dpy));

    } else {
        /* Create primary selection source */
        struct lua_primary_source *source = calloc(1, sizeof(*source));
        if (!source) {
            lua_pop(L, 1);
            return 1;
        }

        wlr_primary_selection_source_init(&source->base, &lua_primary_source_impl);
        source->acquire = acquire;
        acquire->primary_source = source;

        /* Add MIME types */
        if (lua_istable(L, -1)) {
            lua_pushnil(L);
            while (lua_next(L, -2) != 0) {
                if (lua_isstring(L, -1)) {
                    const char *mime = lua_tostring(L, -1);
                    char **p = wl_array_add(&source->base.mime_types, sizeof(*p));
                    if (p)
                        *p = strdup(mime);
                }
                lua_pop(L, 1);
            }
        } else {
            /* Default to text/plain if no MIME types specified */
            char **p = wl_array_add(&source->base.mime_types, sizeof(*p));
            if (p)
                *p = strdup("text/plain");
        }
        lua_pop(L, 1); /* pop mime_types */

        /* Listen for destroy */
        acquire->destroy.notify = handle_source_destroy;
        wl_signal_add(&source->base.events.destroy, &acquire->destroy);

        selection_acquire_take(L, acquire);
        wlr_seat_set_primary_selection(seat, &source->base,
                                       wl_display_get_serial(dpy));
    }

    return 1;
}

/** Get whether the acquire is still active.
 */
static int
luaA_selection_acquire_get_active(lua_State *L, selection_acquire_t *acquire)
{
    lua_pushboolean(L, acquire->active);
    return 1;
}

/** Collector. An acquire that still owns a source is only collected while
 * its state closes. The seat outlives the state and keeps the source, so the
 * source forgets the acquire and closes the pipe of any later paste.
 * Makes no Lua call.
 */
static void
selection_acquire_wipe(selection_acquire_t *acquire)
{
    acquire->ref = LUA_NOREF;
    selection_acquire_disconnect(acquire);
    selection_acquire_remove_idle(acquire);
    if (acquire->source)
        acquire->source->acquire = NULL;
    if (acquire->primary_source)
        acquire->primary_source->acquire = NULL;
    acquire->source = NULL;
    acquire->primary_source = NULL;
    acquire->active = false;
}

/** Release every acquire at hot-reload.
 *
 * The destroy listener is embedded in the userdata and the seat keeps the source
 * alive, so after a reload the next clipboard change dispatches
 * handle_source_destroy on an object from the destroyed state, which also
 * luaL_unrefs an old-state ref against the new state's tracking table. Clearing
 * the seat matters as much as unlinking: a source left in place would keep
 * serving pastes out of dead userdata.
 */
void
selection_acquire_hot_reload(lua_State *L)
{
    lua_pushliteral(L, REGISTRY_ACQUIRE_TABLE_INDEX);
    lua_rawget(L, LUA_REGISTRYINDEX);

    lua_pushnil(L);
    while (lua_next(L, -2) != 0) {
        selection_acquire_t *acquire = luaA_toudata(L, -1, &selection_acquire_class);
        if (acquire) {
            /* Unlink first, so clearing the seat cannot re-enter
             * handle_source_destroy on a half-torn object. */
            selection_acquire_disconnect(acquire);
            selection_acquire_remove_idle(acquire);
            selection_acquire_clear_seat(acquire);
            acquire->active = false;
            acquire->source = NULL;
            acquire->primary_source = NULL;
            /* Dropped, not unref'd: the ref belongs to the old state. */
            acquire->ref = LUA_NOREF;
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
}

void
selection_acquire_class_setup(lua_State *L)
{
    static const struct luaL_Reg selection_acquire_methods[] =
    {
        LUA_CLASS_METHODS(selection_acquire)
        { "__call", luaA_selection_acquire_new },
        { NULL, NULL }
    };

    static const struct luaL_Reg selection_acquire_meta[] =
    {
        LUA_OBJECT_META(selection_acquire)
        LUA_CLASS_META
        { "release", luaA_selection_acquire_release },
        { NULL, NULL }
    };

    /* Create registry table for tracking active acquires */
    lua_pushliteral(L, REGISTRY_ACQUIRE_TABLE_INDEX);
    lua_newtable(L);
    lua_rawset(L, LUA_REGISTRYINDEX);

    luaA_class_setup(L, &selection_acquire_class, "selection_acquire",
                     NULL,
                     (lua_class_allocator_t) selection_acquire_new,
                     (lua_class_collector_t) selection_acquire_wipe,
                     NULL,
                     luaA_class_index_miss_property, luaA_class_newindex_miss_property,
                     selection_acquire_methods,
                     selection_acquire_meta);

    luaA_class_add_property(&selection_acquire_class, "active",
                            NULL,
                            (lua_class_propfunc_t) luaA_selection_acquire_get_active,
                            NULL);
}

// vim: filetype=c:expandtab:shiftwidth=4:tabstop=8:softtabstop=4:textwidth=80
