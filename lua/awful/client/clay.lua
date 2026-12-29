-- The client composite as nodes (spec R100): the frame with its border,
-- the titlebar hosts, the slot and the surface leaf. awful.layout expands a
-- suite's {client = c} leaves through describe before handing the tree to
-- the screen; declare.c reads no client field to compose it.
local gdebug = require("gears.debug")
local wclay = require("wibox.clay")

local animation = require("somewm.animation")
local capi = {client = client}
local GLib = require("lgi").GLib
local clay = {}
local previous = setmetatable({}, {__mode = "k"})
local paths = setmetatable({}, {__mode = "k"})

local allocation_keys = {"w", "h", "wsrc", "hsrc", "float", "x", "y", "parent", "own", "_attach"}
local bounds = {wmin = "min_width", wmax = "max_width", hmin = "min_height", hmax = "max_height"}

local function bar(c, name, side, horizontal)
    local drawable, size = c["titlebar_" .. side](c)
    if size == 0 then return nil end
    if horizontal then
        return {name = name, host = drawable, w = "grow", h = size, hsrc = "theme"}
    end
    return {name = name, host = drawable, w = size, h = "grow", wsrc = "theme"}
end

-- A max hint at or past the reader's range leaves its axis unbounded, as
-- the protocol's 0 does; the client warns once per field.
local unbounded_warned = setmetatable({}, {__mode = "k"})
local function surface(c, fullscreen)
    local node = {name = "SURFACE", surface = c, float = true, w = "grow", h = "grow"}
    if c.size_hints_honor and not fullscreen then
        local hints = c.size_hints
        for key, field in pairs(bounds) do
            local value = hints[field] or 0
            if value >= 1e6 and (key == "wmax" or key == "hmax") then
                local warned = unbounded_warned[c] or {}
                unbounded_warned[c] = warned
                if not warned[field] then
                    warned[field] = true
                    gdebug.print_warning("awful.client.clay: client " .. tostring(c.class) ..
                        " " .. field .. " " .. string.format("%d", value) ..
                        " is past the solver's range, the axis is unbounded")
                end
            elseif value > 0 then
                node[key] = value
                node.wsrc, node.hsrc = "protocol", "protocol"
            end
        end
    end
    return node
end

local function shape_radius(c)
    local shape = c.shape
    if shape == nil then return 0 end
    if type(shape) == "number" then return shape end
    return wclay.shape_radius(shape)
end

-- The corners of the shape, less the border as a wibox's content takes
-- them: a titlebar on an edge takes that edge's corners, the surface the
-- rest. The frame clips all of these pieces to its outer radius.
local function assign_corners(radius, bw, top, right, bottom, left, pixels)
    local r = math.max(radius - bw, 0)
    if r <= 0 then return end
    local radii = {r, r, r, r}  -- top-left, top-right, bottom-right, bottom-left
    if top then top.radii = {r, r, 0, 0}; radii[1], radii[2] = 0, 0 end
    if bottom then bottom.radii = {0, 0, r, r}; radii[3], radii[4] = 0, 0 end
    if left then left.radii = {radii[1], 0, 0, radii[4]}; radii[1], radii[4] = 0, 0 end
    if right then right.radii = {0, radii[2], radii[3], 0}; radii[2], radii[3] = 0, 0 end
    pixels.radii = radii
end

-- The bars around a slot, top to bottom: the top bar, a row of the left
-- bar, the slot and the right bar, the bottom bar.
local function around(top, right, bottom, left, slot, row_name)
    local body = slot
    if left or right then
        local row = {}
        row[#row + 1] = left
        row[#row + 1] = slot
        row[#row + 1] = right
        body = {name = row_name, w = "grow", h = "grow", children = row}
    end
    local children = {}
    children[#children + 1] = top
    children[#children + 1] = body
    children[#children + 1] = bottom
    return children
end

-- An empty node holding a bar's place in the probe.
local function spacer(name, node)
    if not node then return nil end
    if node.w == "grow" then return {name = name, w = "grow", h = node.h, hsrc = "theme"} end
    return {name = name, w = node.w, h = "grow", wsrc = "theme"}
end

local function padded(allocation)
    local pad = allocation.pad
    return pad and (pad[1] ~= 0 or pad[2] ~= 0 or pad[3] ~= 0 or pad[4] ~= 0)
end

-- Only a freely floating allocation accepts the client's own geometry.
-- Tiled, fullscreen, maximized and aspect-constrained clients acknowledge
-- the solved policy. An explicit layout allocation remains authoritative.
local function freely_floating(c, allocation, fullscreen)
    return allocation.float and allocation._attach == "output" and not padded(allocation)
        and allocation.wsrc == "user" and allocation.hsrc == "user"
        and not fullscreen and not c.maximized and c.aspect_ratio == 0
        and not c.maximized_horizontal and not c.maximized_vertical
end

--- The composite for c at a layout's allocation: the frame carries the
-- allocation's sizing, words and float; a padded float is a cell holding
-- the frame at its whole inset. When the client drew a size other than the
-- one configured (c._committed_size), the frame holds a cut filling it,
-- with the chrome inside, which wraps the surface at the drawn size from
-- the frame's top-left, and the probe, the frame's box less the border and
-- bars, whose size is what the client is configured. The chrome clips: a
-- clip element takes none of its children's minimum (third_party/clay.h:
-- 1893-1925), so a drawn size past the allocation is cut at it, and the
-- cut keeps the drawn size out of the frame's length. A freely floating
-- frame instead fits the drawn size, with no cut and no probe.
function clay.describe(c, allocation, order)
    local frame = {name = "CLIENT", client = c, dir = "y"}
    for _, key in ipairs(allocation_keys) do frame[key] = allocation[key] end
    local reference
    local fullscreen = c.fullscreen
    local bw = fullscreen and 0 or c.border_width
    local top, right, bottom, left
    if not fullscreen then
        top = bar(c, "TITLEBAR", "top", true)
        right = bar(c, "TITLEBAR_RIGHT", "right", false)
        bottom = bar(c, "TITLEBAR_BOTTOM", "bottom", true)
        left = bar(c, "TITLEBAR_LEFT", "left", false)
    end
    local request = c._x11_configure
    frame.x11_configure_serial = request and request.serial or nil
    local floating = freely_floating(c, allocation, fullscreen)
    frame.follows_commit = floating
    local accept = request and request.gravity and floating
    local committed = c._committed_size
    local pixels = surface(c, fullscreen)
    local slot = {name = "SLOT", w = "grow", h = "grow", children = {pixels}}
    if committed then
        pixels.w, pixels.h, pixels.wsrc, pixels.hsrc = committed.width, committed.height, "protocol", "protocol"
        pixels.wmin, pixels.wmax, pixels.hmin, pixels.hmax = nil, nil, nil, nil
        slot.w, slot.h, slot.wsrc, slot.hsrc = committed.width, committed.height, "protocol", "protocol"
    elseif floating and not accept then
        -- Past a size hint the slot takes the hint and the frame fits it.
        local chrome = {w = 2 * bw + (left and left.w or 0) + (right and right.w or 0),
            h = 2 * bw + (top and top.h or 0) + (bottom and bottom.h or 0)}
        for axis, extent in pairs(chrome) do
            local content = frame[axis] - extent
            local size = content
            if pixels[axis .. "min"] then size = math.max(size, pixels[axis .. "min"]) end
            if pixels[axis .. "max"] then size = math.min(size, pixels[axis .. "max"]) end
            if size ~= content then
                slot[axis], slot[axis .. "src"] = size, "protocol"
                frame[axis], frame[axis .. "src"] = "fit", "protocol"
            end
        end
    end
    local radius = fullscreen and 0 or shape_radius(c)
    local path = not fullscreen and radius == nil
    if not fullscreen and radius then
        assign_corners(radius, bw, top, right, bottom, left, pixels)
    end
    local content_radius = not fullscreen and c.content_radius or 0
    local content_rounded
    if type(content_radius) == "table" then
        pixels.radii = {content_radius.top_left, content_radius.top_right,
            content_radius.bottom_right, content_radius.bottom_left}
        for _, r in ipairs(pixels.radii) do content_rounded = content_rounded or r > 0 end
    elseif content_radius > 0 then
        pixels.radii = {content_radius, content_radius, content_radius, content_radius}
        content_rounded = true
    end
    local box, cut = frame
    if committed and floating then
        -- The frame fits the drawn size: Clay adds the border and bars, and
        -- the solve's readback writes the frame into c:geometry().
        frame.w, frame.h, frame.wsrc, frame.hsrc = "fit", "fit", "protocol", "protocol"
    elseif committed then
        box = {name = "CHROME", client = c, dir = "y", w = "fit", h = "fit", scroll = "both"}
        -- A PERCENT element reports no length while its parent closes
        -- (third_party/clay.h:1934-1953), so the cut gives the frame none of
        -- the drawn size and the cell never follows what the client drew,
        -- which the next configure would follow in turn.
        cut = {name = "CHROME_CUT", w = {percent = 1}, h = {percent = 1},
            wsrc = "theme", hsrc = "theme", dir = "y", children = {box}}
        local probe = surface(c, fullscreen)
        probe.name, probe.probe = "CONFIGURE", true
        frame.children = {cut, {name = "PROBE", float = true, w = "grow", h = "grow", dir = "y",
            pad = {bw, bw, bw, bw}, children = around(spacer("PROBE_TOP", top), spacer("PROBE_RIGHT", right),
                spacer("PROBE_BOTTOM", bottom), spacer("PROBE_LEFT", left),
                {name = "PROBE_SLOT", w = "grow", h = "grow", children = {probe}}, "PROBE_BODY")}}
    end
    box.children = around(top, right, bottom, left, slot, "CLIENT_BODY")
    box.pad = {bw, bw, bw, bw}
    if radius and radius > 0 then
        frame.radius, frame.clip = radius, true
        box.radius = radius
    end
    if accept then
        -- The requested content is a measurement inside the slot. FIT and
        -- protocol limits let Clay size that slot, then fit its titlebars
        -- and border around it. No content-to-frame dimension arithmetic.
        local desired = {name = "X11_CONTENT_REQUEST", w = request.width or 0,
            h = request.height or 0, wsrc = "protocol", hsrc = "protocol"}
        table.insert(slot.children, 1, desired)
        for key, field in pairs(bounds) do pixels[key] = request[field] end
        for _, axis in ipairs {"w", "h"} do
            if request[axis == "w" and "width" or "height"] then
                frame[axis], frame[axis .. "src"] = "fit", "protocol"
                slot[axis], slot[axis .. "src"] = "fit", "protocol"
                slot[axis .. "min"], slot[axis .. "max"] = pixels[axis .. "min"], pixels[axis .. "max"]
                for _, child in ipairs(box.children) do
                    if child.name == "CLIENT_BODY" then child[axis] = "fit" end
                end
            end
        end
        -- Position requests are interpreted against the last measured
        -- frame/content pair. StaticGravity is a content-origin reference;
        -- other gravities attach matching points of the frame and the
        -- protocol reference box, so Clay resolves their size-dependent shift.
        frame.x, frame.y = request.x - c.screen.geometry.x, request.y - c.screen.geometry.y
        if request.gravity ~= 10 then
            local g = request.gravity - 1
            local point = (g % 3) * 3 + math.floor(g / 3)
            reference = {name = "X11_REFERENCE", float = true, _attach = "output",
                x = frame.x, y = frame.y, w = request.reference_width,
                h = request.reference_height, wsrc = "protocol", hsrc = "protocol", children = {frame}}
            frame.x, frame.y, frame._attach = 0, 0, nil
            frame.parent, frame.own = point, point
        end
    end
    -- A titlebar fills a fitted axis instead of stretching the frame past
    -- the slot (third_party/clay.h:1934-1953).
    if box.w == "fit" then
        if top then top.w = {percent = 1} end
        if bottom then bottom.w = {percent = 1} end
    end
    if box.h == "fit" then
        if left then left.h = {percent = 1} end
        if right then right.h = {percent = 1} end
    end
    if path then
        local shape = c.shape
        frame.clip = true
        local cached = paths[c]
        if not cached or cached.shape ~= shape or cached.bw ~= bw then
            cached = {shape = shape, bw = bw, ops = function(w, h)
                return wclay.shape_ops(shape, w - bw, h - bw, bw / 2, bw / 2)
            end}
            paths[c] = cached
        end
        frame.shape = cached.ops
        if bw > 0 then frame.stroke, frame.stroke_width = {c:_border_rgba()}, bw end
    elseif bw > 0 then
        box.border, box.bw = {c:_border_rgba()}, {bw, bw, bw, bw}
    end
    if content_rounded then
        -- Only the surface cutouts need backing. Painting behind titlebars
        -- would tint their antialiased outer edges with this color.
        -- Borderless backing shares the surface draw to avoid a separate
        -- colored antialias layer. With a border, SLOT paints below its ring.
        local backing = bw == 0 and pixels or slot
        backing.bg = c._private and c._private.content_background_rgba or {c:_border_rgba()}
    end
    local state = previous[c]
    local focused = capi.client.focus == c
    local now = GLib.get_monotonic_time()
    local trigger, started = "layout", nil
    local focus_started = state and state.focus_started
    local stagger = order and order > 1 and animation.stagger(c) or 0
    local extra = stagger > 0 and {stagger_delay = (order - 1) * stagger} or nil
    if not state then
        trigger, started = "appear", now
    elseif state.hidden then
        trigger, started = "tag", now
    else
        if state.maximized ~= c.maximized or state.fullscreen ~= fullscreen then
            trigger, started = "maximize", now
        elseif state.floating ~= c.floating then
            trigger, started = "floating", now
        elseif state.started then
            local active_dur = animation.duration(c, state.trigger)
            if active_dur > 0 and (now - state.started) / 1e6 < active_dur + animation.delay(c, state.trigger, extra) then
                -- clay.h:4727 reads the duration from the current declaration each frame,
                -- so a redeclare while the transition runs must not change it.
                trigger, started = state.trigger, state.started
            end
        end
        if state.focused ~= focused then focus_started = now end
    end
    local triggers = trigger
    if focus_started and (now - focus_started) / 1e6
            < animation.duration(c, "focus") + animation.delay(c, "focus", extra) then
        triggers = {trigger, "focus"}
    else
        focus_started = nil
    end
    frame.transition = animation.word(c, triggers, extra)
    if (trigger == "appear" or trigger == "tag") and not (frame.transition and frame.transition.enter) then
        trigger, started = "layout", nil
    end
    if frame.transition and (animation.has_effect(frame.transition.enter, "grow")
        or animation.has_effect(frame.transition.exit, "grow")
        or animation.has_effect(frame.transition.tag_exit, "grow")) then
        frame.scroll = "both"
        -- A clipping frame leaves its children at their size while it
        -- animates; the cut clips in the chrome's place, so a larger chrome
        -- keeps its size too, as it would in the frame directly.
        if cut then cut.scroll, box.scroll = "both", nil end
    end
    if not path and box ~= frame and frame.transition and type(frame.transition.properties) == "table" then
        -- The border eases on the frame's clock: the same curve and delay.
        box.transition = {properties = "border_color", duration = frame.transition.duration,
            easing = frame.transition.easing, delay = frame.transition.delay}
    end
    previous[c] = {maximized = c.maximized, fullscreen = fullscreen, floating = c.floating,
        trigger = trigger, started = started, focused = focused, focus_started = focus_started}
    local pad = allocation.pad
    if not (allocation.float and padded(allocation)) then
        return reference or frame
    end
    local cell = {name = "CELL", client = c, pad = pad, children = {frame}}
    for _, key in ipairs(allocation_keys) do cell[key], frame[key] = allocation[key], nil end
    frame.w, frame.h, frame.wsrc, frame.hsrc = {percent = 1}, {percent = 1}, "theme", "theme"
    return cell
end

if capi.client.connect_signal then
    capi.client.connect_signal("request::manage", function(c) previous[c] = nil end)
end
if tag and tag.connect_signal then
    tag.connect_signal("property::selected", function()
        for c, state in pairs(previous) do
            if c.valid and not c:isvisible() then state.hidden = true end
        end
    end)
end

return clay
