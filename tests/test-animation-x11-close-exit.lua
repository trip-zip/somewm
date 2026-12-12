-- timeout: 45
-- Managed X11 clients take the same unmapnotify close-exit path as XDG clients.
local runner = require('_runner')
local async = require('_async')
local awful = require('awful')
local ruled = require('ruled')
local capture = require('_widget_capture')
local surface = require('gears.surface')
local utils = require('_utils')
local s = screen[1]

if os.getenv("WLR_BACKENDS") == "headless" then
    return runner.skip("XWayland tests require visual mode (HEADLESS=0)")
end

local HINTS_CLIENT = utils.binary_or_skip('./build-test/test-x11-hints-client')
if not HINTS_CLIENT then return end
local GRAB_CLIENT = utils.binary_or_skip('./build-test/test-x11-grab-client')
if not GRAB_CLIENT then return end

local BG = 32
local WHITE = 255

local function dump()
    return awesome._clay_tree(s)
end

local function read_rgb(x, y)
    return capture.read(surface(s.content), x, y)
end

local function exiting_line()
    for line in dump():gmatch('[^\n]+') do
        if line:match('^  %- ') then
            return line
        end
    end
end

local function exiting_alpha()
    local line = exiting_line()
    if not line then return nil end
    return tonumber(line:match('fade_alpha ([%d.]+)')) or 0
end

runner.run_async(function()
    local wall = awful.wallpaper {screen = s, bg = '#202020'}
    mouse.coords{x = 1200, y = 650}

    -- Warm up XWayland before spawning the test client.
    do
        local warm = awful.spawn(string.format("%s /dev/null warmup_x11_close 0 0 50 50",
            GRAB_CLIENT))
        assert(type(warm) == "number", "warm-up spawn failed: " .. tostring(warm))
        local wc
        async.wait_for_condition(function()
            for _, cc in ipairs(client.get()) do
                if cc.name == "warmup_x11_close" then wc = cc; return true end
            end
        end, 10)
        assert(wc, "warm-up X client did not appear")
        os.execute("kill -9 " .. warm .. " 2>/dev/null")
        async.wait_for_condition(function() return not wc.valid end, 5)
        async.sleep(0.2)
    end

    ruled.client.append_rule {
        rule = {class = 'X11_CLOSE_EXIT'},
        properties = {
            floating = true, border_width = 0, shadow = false, titlebars_enabled = false,
            x = 200, y = 120, width = 200, height = 140,
            animation = {duration = 1.6, easing = 'linear', disappear = {opacity = 0}},
        },
    }
    awful.spawn {HINTS_CLIENT, 'X11_CLOSE_EXIT', 'base'}
    local c = assert(async.wait_for_client('X11_CLOSE_EXIT', 5))
    c:geometry {x = 200, y = 120, width = 200, height = 140}
    assert(async.wait_for_condition(function()
        return read_rgb(300, 190) == WHITE
    end, 3, .02), 'X11 client did not paint white content: got ' .. tostring(read_rgb(300, 190)))

    c:kill()
    assert(async.wait_for_condition(function() return not c.valid end, 3, .01), 'X11 client did not unmanage')
    assert(async.wait_for_condition(function()
        local a = exiting_alpha()
        return a and a > 0.15 and a < 0.75
    end, 2, .01), 'X11 close exit did not start:\n' .. dump())
    local a_before = exiting_alpha()
    local mid_r = read_rgb(300, 190)
    local a_after = exiting_alpha() or a_before
    local low = BG + (WHITE - BG) * (1 - math.max(a_before, a_after))
    local high = BG + (WHITE - BG) * (1 - math.min(a_before, a_after))
    assert(mid_r >= low - 6 and mid_r <= high + 6,
        string.format('X11 close exit content wrong: got %d expected %.1f..%.1f (alpha %.3f..%.3f)\n%s',
            mid_r, low, high, a_before, a_after, dump()))

    assert(async.wait_for_condition(function()
        return not exiting_line()
    end, 4, .02), 'X11 exiting line remained:\n' .. dump())
    assert(not dump():find('FADE_START', 1, true), 'X11 overlay remained:\n' .. dump())
    assert(read_rgb(300, 190) == BG, 'X11 close exit did not settle to background: ' .. read_rgb(300, 190))
    assert(#client.get() == 0, 'X11 client survived unmanage')

    wall:remove_screen(s)
    runner.done()
end)
