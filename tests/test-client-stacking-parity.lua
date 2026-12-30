-- Client stacking parity across tiled, maximized, floating, below, and fullscreen clients.
local runner = require("_runner")
local async = require("_async")
local awful = require("awful")
local capture = require("_widget_capture")
local surface = require("gears.surface")
local utils = require("_utils")

local binary = assert(utils.binary_or_skip("./build-test/test-transient-client"))
local pointer = assert(utils.binary_or_skip("./build-test/test-virtual-pointer-client"))

local s = screen[1]
local TILE_BG = "#cc3300"
local TILE_BAR = "#ffff00"
local OTHER_BG = "#0033cc"

local function pixel(x, y)
    local r, g, b = capture.read(surface(s.content), x, y)
    return string.format("#%02x%02x%02x", r, g, b)
end

local function wait_pixel(x, y, want, label)
    local got
    local ok = async.wait_for_condition(function()
        got = pixel(x, y)
        return got == want
    end, 3, 0.02)
    assert(ok, string.format("%s: pixel (%d,%d) want %s, got %s\n%s",
        label, x, y, want, tostring(got), awesome._clay_tree(s)))
end

local function declare_pos(obj)
    for i, item in ipairs(awesome._test_declare_order(s)) do
        if item == obj then return i end
    end
    return nil
end

local function wait_above(top, bottom, label)
    local ok = async.wait_for_condition(function()
        local tp, bp = declare_pos(top), declare_pos(bottom)
        return tp and bp and tp > bp
    end, 3, 0.02)
    assert(ok, string.format("%s: expected %s declared after %s\n%s",
        label, tostring(top.class), tostring(bottom.class), awesome._clay_tree(s)))
end

local function click_hits(x, y, expected, a, b, label)
    local hit = nil
    local function record(c)
        return function() hit = c end
    end
    local ha, hb = record(a), record(b)
    a:connect_signal("button::press", ha)
    b:connect_signal("button::press", hb)
    local done = false
    awful.spawn.easy_async({ pointer, "click", tostring(x), tostring(y), "1280", "720", "left" },
        function(_, _, _, code)
            assert(code == 0, label .. ": pointer helper failed")
            done = true
        end)
    assert(async.wait_for_condition(function() return done and hit ~= nil end, 3, 0.02),
        label .. ": no click received at " .. x .. "," .. y)
    a:disconnect_signal("button::press", ha)
    b:disconnect_signal("button::press", hb)
    assert(hit == expected, string.format("%s: click (%d,%d) hit %s, expected %s",
        label, x, y, tostring(hit and hit.class), tostring(expected.class)))
end

runner.run_async(function()
    local original_layout = s.selected_tag.layout
    local original_gap = s.selected_tag.gap

    s.selected_tag.layout = awful.layout.suit.tile
    s.selected_tag.gap = 0

    awful.spawn { binary, "stack_tiled", "/dev/null", "0", "ffcc3300" }
    awful.spawn { binary, "stack_other", "/dev/null", "0", "ff0033cc" }
    local a = assert(async.wait_for_client("stack_tiled", 5))
    local b = assert(async.wait_for_client("stack_other", 5))

    a.floating, a.border_width, a.shadow, a.animation = false, 2, false, false
    b.floating, b.border_width, b.shadow, b.animation = false, 0, false, false
    awful.titlebar(a, { size = 24, bg_normal = TILE_BAR, bg_focus = TILE_BAR })
    if awful.client.tiled(s)[1] ~= a then a:swap(b) end
    mouse.coords { x = 1200, y = 650 }

    local tx, ty = 100, 12   -- inside A's titlebar
    local sx, sy = 100, 120  -- inside A's surface
    local function assert_top(top, label)
        local bottom = top == a and b or a
        local bar_color = top == a and TILE_BAR or OTHER_BG
        local bg_color = top == a and TILE_BG or OTHER_BG
        wait_above(top, bottom, label)
        wait_pixel(tx, ty, bar_color, label .. " (titlebar)")
        wait_pixel(sx, sy, bg_color, label .. " (surface)")
        click_hits(sx, sy, top, a, b, label .. " (hit-test)")
    end

    -- 1. Maximized + tiled (same LAYER_NORMAL band).
    b.maximized = true
    b:raise()
    assert_top(b, "maximized B raised above tiled A")

    a:emit_signal("request::activate", "client.focus.byidx", { raise = true })
    assert_top(a, "activating tiled A raises above unfocused maximized B")
    assert(b.maximized, "B remains maximized")
    assert(client.focus == a, "A has focus")

    a:lower()
    assert_top(b, "lowering tiled A places maximized B above A")

    a:raise()
    wait_above(a, b, "re-raising tiled A above maximized B")
    b:raise()
    wait_above(b, a, "re-raising maximized B above tiled A")
    wait_pixel(sx, sy, OTHER_BG, "after re-raise B, maximized B covers A surface")
    io.stderr:write("[PASS] maximized + tiled stacking and hit-testing\n")

    -- 2. Floating + tiled (same LAYER_NORMAL band).
    b.maximized = false
    b.floating = true
    b:geometry { x = 0, y = 0, width = 400, height = 300 }
    b:raise()
    assert_top(b, "floating B raised above tiled A")

    a:raise()
    assert_top(a, "tiled A raised above floating B")

    a:lower()
    assert_top(b, "lowering tiled A places floating B above A")
    io.stderr:write("[PASS] floating + tiled stacking and hit-testing\n")

    -- 3. below floating + normal tiled.
    b.below = true
    b:raise()
    assert_top(a, "below floating B stays below normal tiled A even after raise")

    b.below = false
    b:raise()
    assert_top(b, "clearing below lets floating B raise above tiled A")
    io.stderr:write("[PASS] below floating stays under normal tiled frame and surface\n")

    -- 4. Unfocused fullscreen remains in LAYER_FULLSCREEN above normal clients.
    b.fullscreen = true
    client.focus = a
    a:raise()
    wait_above(b, a, "unfocused fullscreen B stays above focused raised tiled A")
    wait_pixel(sx, sy, OTHER_BG, "unfocused fullscreen B covers tiled A")
    assert(b.fullscreen and client.focus == a, "B stayed fullscreen while A held focus")
    io.stderr:write("[PASS] unfocused fullscreen remains above normal tiled client\n")

    a:kill()
    b:kill()
    assert(async.wait_for_no_clients(3))
    s.selected_tag.layout = original_layout
    s.selected_tag.gap = original_gap
    runner.done()
end)
