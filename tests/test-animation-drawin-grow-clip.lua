-- A bordered wibox or popup that grows in or out shows its content only inside
-- the growing frame, not at its settled size behind it.
local runner = require('_runner')
local async = require('_async')
local awful = require('awful')
local wibox = require('wibox')
local capture = require('_widget_capture')
local surface = require('gears.surface')
local utils = require('_utils')
local s = screen[1]
local seconds = 2

local function dump()
    return awesome._clay_tree(s)
end

local function box(role)
    for line in dump():gmatch('[^\n]+') do
        if line:match('^%s*' .. role .. ' ') then
            local x, y, w, h = line:match('box (%-?%d+),(%-?%d+) (%d+)x(%d+)')
            if x then return {x = tonumber(x), y = tonumber(y), w = tonumber(w), h = tonumber(h)} end
        end
    end
end

-- Capture s.content and, when headless, one grim frame so both corner reads
-- see the same moment.
local function shot()
    local content, width, header, data = surface(s.content)
    if utils.is_headless() then
        local path, done, failure = os.tmpname(), false
        awful.spawn.easy_async({'grim', '-t', 'ppm', path}, function(_, stderr, _, code)
            if code == 0 then
                local file = assert(io.open(path, 'rb'))
                data = file:read('*a')
                file:close()
            else failure = stderr end
            os.remove(path)
            done = true
        end)
        assert(async.wait_for_condition(function() return done end, 2, .01), 'grim timed out')
        assert(not failure, failure)
        width, header = data:match('^P6%s+(%d+)%s+%d+%s+255%s()')
        assert(width, 'grim did not produce P6')
    end
    return function(x, y)
        local r, g, b = capture.read(content, x, y)
        local values = {r, g, b}
        if data then
            local offset = header + (y * tonumber(width) + x) * 3
            for channel = 0, 2 do values[#values + 1] = data:byte(offset + channel) end
        end
        return values
    end
end

local function exact(values, expected, what)
    for _, value in ipairs(values) do
        assert(value == expected, what .. ': pixel ' .. value .. ' expected ' .. expected .. '\n' .. dump())
    end
end

local function wait_exact(x, y, expected, what)
    local values
    for _ = 1, 40 do
        values = shot()(x, y)
        local ok = true
        for _, value in ipairs(values) do
            if value ~= expected then ok = false; break end
        end
        if ok then return end
        async.sleep(.05)
    end
    exact(values, expected, what)
end

-- Mid-transition the frame is smaller than settled: the settled content's
-- far corner lies outside it and shows the wallpaper; the near corner shows
-- the content.
local function clipped(role, corner, what)
    local mid = assert(box(role), what .. ': no ' .. role .. '\n' .. dump())
    assert(mid.w > 30 and mid.h > 30 and mid.x + mid.w <= corner.x and mid.y + mid.h <= corner.y,
        what .. ': frame not mid-grow\n' .. dump())
    local frame = shot()
    exact(frame(mid.x + 10, mid.y + 10), 224, what .. ' near corner')
    exact(frame(corner.x, corner.y), 32, what .. ' far corner')
end

runner.run_async(function()
    local wall = awful.wallpaper {screen = s, bg = '#202020'}
    mouse.coords{x = 1200, y = 650}
    local policy = {visible = {duration = seconds, enter = 'grow', exit = 'grow'}}

    local bar = wibox {screen = s, x = 400, y = 200, width = 200, height = 100,
        visible = false, shadow = false, bg = '#00000000', border_width = 4, border_color = '#a0a0a0',
        widget = capture.leaf_widget(200, 100, '#e0e0e0'), animation = policy}
    local far = {x = 400 + 190, y = 200 + 90}
    bar.visible = true
    async.sleep(.3 * seconds)
    clipped('WIBOX', far, 'wibox entrance')
    async.sleep(.7 * seconds)
    wait_exact(far.x, far.y, 224, 'wibox settled')
    bar.visible = false
    async.sleep(.3 * seconds)
    clipped('%-', far, 'wibox exit')
    async.sleep(.7 * seconds)
    assert(async.wait_for_condition(function() return not box('%-') end, 2, .05), 'wibox exit did not settle')

    local popup = awful.popup {screen = s, placement = awful.placement.top_left, visible = false,
        shadow = false, bg = '#00000000', border_width = 4, border_color = '#a0a0a0',
        widget = capture.leaf_widget(200, 100, '#e0e0e0'), animation = policy}
    far = {x = 4 + 190, y = 4 + 90}
    popup.visible = true
    async.sleep(.3 * seconds)
    clipped('POPUP', far, 'popup entrance')
    async.sleep(.7 * seconds)
    wait_exact(far.x, far.y, 224, 'popup settled')
    popup.visible = false
    async.sleep(.3 * seconds)
    clipped('%-', far, 'popup exit')
    async.sleep(.7 * seconds)
    assert(async.wait_for_condition(function() return not box('%-') end, 2, .05), 'popup exit did not settle')

    wall:remove_screen(s)
    io.stderr:write('[PASS] grown drawins clip their content to the frame\n')
    runner.done()
end)
