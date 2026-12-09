/*
 * selection_transfer.c - selection data transfer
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

#include "objects/selection_transfer.h"
#include "common/luaobject.h"
#include "common/lualib.h"
#include "globalconf.h"
#include "somewm_api.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <xcb/xcb.h>

#define REGISTRY_TRANSFER_TABLE_INDEX "somewm_selection_transfers"

typedef struct selection_transfer_t
{
    LUA_OBJECT_HEADER
    /** File descriptor to write data to */
    int fd;
    /** MIME type being transferred */
    char *mime_type;
    /** Whether send has been called */
    bool finished;
    /** Lua registry reference that keeps the transfer alive while bytes are pending */
    int ref;
    /** Writable fd source while bytes are pending */
    struct wl_event_source *write_source;
    /** Bytes the pipe has not taken yet */
    char *pending;
    size_t pending_len;
    size_t pending_off;
} selection_transfer_t;

static lua_class_t selection_transfer_class;
LUA_OBJECT_FUNCS(selection_transfer_class, selection_transfer_t, selection_transfer)

/** Reject a selection transfer request (X11-only).
 * \param requestor The requesting window.
 * \param selection The selection atom.
 * \param target The target atom.
 * \param time The timestamp.
 */
void
selection_transfer_reject(xcb_window_t requestor, xcb_atom_t selection,
                          xcb_atom_t target, xcb_timestamp_t time)
{
    /* X11-only: Sends SelectionNotify with property=None.
     * Wayland transfer rejection is handled by closing fd. */
    (void)requestor;
    (void)selection;
    (void)target;
    (void)time;
}

/** Remove the write source, close the fd and free the pending bytes.
 * Makes no Lua call.
 */
static void
selection_transfer_close(selection_transfer_t *transfer)
{
    if (transfer->write_source) {
        wl_event_source_remove(transfer->write_source);
        transfer->write_source = NULL;
    }
    if (transfer->fd >= 0) {
        close(transfer->fd);
        transfer->fd = -1;
    }
    free(transfer->pending);
    transfer->pending = NULL;
    transfer->pending_len = 0;
    transfer->pending_off = 0;
}

/** Write data from *off on until all of it is written or the pipe is full.
 * \return 1 if the pipe is full, 0 when everything is written, -1 on error.
 */
static int
selection_transfer_write(selection_transfer_t *transfer, const char *data, size_t len, size_t *off)
{
    while (*off < len) {
        ssize_t n = write(transfer->fd, data + *off, len - *off);
        if (n >= 0) {
            *off += (size_t) n;
        } else if (errno == EINTR) {
            continue;
        } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return 1;
        } else {
            return -1;
        }
    }
    return 0;
}

static int
selection_transfer_write_handler(int fd, uint32_t mask, void *data)
{
    selection_transfer_t *transfer = data;
    lua_State *L;

    if (mask & WL_EVENT_WRITABLE) {
        int r = selection_transfer_write(transfer, transfer->pending,
                transfer->pending_len, &transfer->pending_off);
        if (r == 1 && !(mask & (WL_EVENT_HANGUP | WL_EVENT_ERROR)))
            return 0;
    } else if (!(mask & (WL_EVENT_HANGUP | WL_EVENT_ERROR))) {
        return 0;
    }

    selection_transfer_close(transfer);

    if (transfer->ref != LUA_NOREF) {
        L = globalconf_get_lua_State();
        lua_pushliteral(L, REGISTRY_TRANSFER_TABLE_INDEX);
        lua_rawget(L, LUA_REGISTRYINDEX);
        luaL_unref(L, -1, transfer->ref);
        lua_pop(L, 1);
        transfer->ref = LUA_NOREF;
    }
    return 0;
}

/** Begin a selection transfer (X11-only).
 * \param L The Lua VM state.
 * \param ud The selection_acquire userdata index.
 * \param requestor The requesting window.
 * \param selection The selection atom.
 * \param target The target atom.
 * \param property The property to write to.
 * \param time The timestamp.
 */
void
selection_transfer_begin(lua_State *L, int ud, xcb_window_t requestor,
                         xcb_atom_t selection, xcb_atom_t target,
                         xcb_atom_t property, xcb_timestamp_t time)
{
    /* X11-only: Creates transfer object and emits request signal.
     * Wayland transfer is initiated via wlr_data_source send callback. */
    (void)L;
    (void)ud;
    (void)requestor;
    (void)selection;
    (void)target;
    (void)property;
    (void)time;
}

/** Handle X11 property notify for selection transfer.
 * \param ev The property notify event.
 */
void
selection_transfer_handle_propertynotify(xcb_property_notify_event_t *ev)
{
    /* X11-only: Handles incremental transfer via property changes.
     * Wayland uses direct fd writes. */
    (void)ev;
}

/** Send data to the requestor.
 * \param L The Lua VM state.
 * \return The number of elements pushed on stack.
 *
 * Usage: transfer:send{data="content"}
 */
static int
luaA_selection_transfer_send(lua_State *L)
{
    selection_transfer_t *transfer = luaA_checkudata(L, 1, &selection_transfer_class);
    const char *data;
    size_t data_len, off = 0;

    if (transfer->finished || transfer->fd < 0) {
        return luaL_error(L, "Transfer already finished or invalid fd");
    }

    luaA_checktable(L, 2);

    lua_getfield(L, 2, "data");
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        return luaL_error(L, "Missing 'data' field in send table");
    }

    data = lua_tolstring(L, -1, &data_len);
    transfer->finished = true;

    /* The fd is non-blocking, so a reader on this thread (a getter of our own
     * acquire) can drain the pipe. What the pipe does not take is written from
     * the event loop. */
    if (data && selection_transfer_write(transfer, data, data_len, &off) == 1) {
        transfer->pending_len = data_len - off;
        transfer->pending = malloc(transfer->pending_len);
        if (transfer->pending) {
            memcpy(transfer->pending, data + off, transfer->pending_len);
            transfer->write_source = wl_event_loop_add_fd(some_get_event_loop(),
                    transfer->fd, WL_EVENT_WRITABLE,
                    selection_transfer_write_handler, transfer);
        }
        if (transfer->write_source) {
            lua_pushliteral(L, REGISTRY_TRANSFER_TABLE_INDEX);
            lua_rawget(L, LUA_REGISTRYINDEX);
            lua_pushvalue(L, 1);
            transfer->ref = luaL_ref(L, -2);
            lua_pop(L, 2);
            return 0;
        }
    }
    lua_pop(L, 1);

    selection_transfer_close(transfer);
    return 0;
}

/** Get the MIME type being transferred.
 * \param L The Lua VM state.
 * \param transfer The transfer object.
 * \return The number of elements pushed on stack.
 */
static int
luaA_selection_transfer_get_mime_type(lua_State *L, selection_transfer_t *transfer)
{
    if (transfer->mime_type)
        lua_pushstring(L, transfer->mime_type);
    else
        lua_pushnil(L);
    return 1;
}

/** Collector. A transfer with bytes pending is only collected while its state
 * closes. Makes no Lua call.
 */
static void
selection_transfer_wipe(selection_transfer_t *transfer)
{
    transfer->ref = LUA_NOREF;
    selection_transfer_close(transfer);
    free(transfer->mime_type);
    transfer->mime_type = NULL;
}

/** Create a new transfer object (called internally by selection_acquire).
 * Pushes the new transfer object onto the Lua stack.
 * \param L The Lua VM state.
 * \param mime_type The MIME type being requested.
 * \param fd The file descriptor to write data to.
 */
void
selection_transfer_create(lua_State *L, const char *mime_type, int fd)
{
    selection_transfer_t *transfer = selection_transfer_new(L);
    int flags = fcntl(fd, F_GETFL);

    if (flags >= 0)
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    transfer->fd = fd;
    transfer->ref = LUA_NOREF;
    transfer->mime_type = strdup(mime_type);
}

/** Abort every transfer with bytes pending at hot-reload.
 * The write source points into userdata of the state being closed. Runs before
 * the state is swapped, while the tracking table is still readable.
 */
void
selection_transfer_hot_reload(lua_State *L)
{
    lua_pushliteral(L, REGISTRY_TRANSFER_TABLE_INDEX);
    lua_rawget(L, LUA_REGISTRYINDEX);

    lua_pushnil(L);
    while (lua_next(L, -2) != 0) {
        selection_transfer_t *transfer = luaA_toudata(L, -1, &selection_transfer_class);
        if (transfer) {
            /* Dropped, not unref'd: the ref belongs to the old state. */
            transfer->ref = LUA_NOREF;
            selection_transfer_close(transfer);
        }
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
}

void
selection_transfer_class_setup(lua_State *L)
{
    static const struct luaL_Reg selection_transfer_methods[] =
    {
        LUA_CLASS_METHODS(selection_transfer)
        { NULL, NULL }
    };

    static const struct luaL_Reg selection_transfer_meta[] =
    {
        LUA_OBJECT_META(selection_transfer)
        LUA_CLASS_META
        { "send", luaA_selection_transfer_send },
        { NULL, NULL }
    };

    /* Create registry table for tracking transfers with bytes pending */
    lua_pushliteral(L, REGISTRY_TRANSFER_TABLE_INDEX);
    lua_newtable(L);
    lua_rawset(L, LUA_REGISTRYINDEX);

    luaA_class_setup(L, &selection_transfer_class, "selection_transfer",
                     NULL,
                     (lua_class_allocator_t) selection_transfer_new,
                     (lua_class_collector_t) selection_transfer_wipe,
                     NULL,
                     luaA_class_index_miss_property, luaA_class_newindex_miss_property,
                     selection_transfer_methods,
                     selection_transfer_meta);

    luaA_class_add_property(&selection_transfer_class, "mime_type",
                            NULL,
                            (lua_class_propfunc_t) luaA_selection_transfer_get_mime_type,
                            NULL);
}

// vim: filetype=c:expandtab:shiftwidth=4:tabstop=8:softtabstop=4:textwidth=80
