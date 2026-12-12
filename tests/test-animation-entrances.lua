-- timeout: 60
local runner = require('_runner')
local async = require('_async')
local awful = require('awful')
local beautiful = require('beautiful')
local ruled = require('ruled')
local wibox = require('wibox')
local ui = require('ui')
local surface = require('gears.surface')
local GLib = require('lgi').GLib
local utils = require('_utils')
local capture = require('_widget_capture')
local binary = assert(utils.binary_or_skip('./build-test/test-transient-client'))
local s = screen[1]

local function dump()
    local text = awesome._clay_tree(s)
    return text
end

local function box(role)
    for line in dump():gmatch('[^\n]+') do
        if line:match('^%s*' .. role .. ' ') then
            local x, y, w, h = line:match('box (%-?%d+),(%-?%d+) (%d+)x(%d+)')
            if x then return tonumber(x), tonumber(y), tonumber(w), tonumber(h) end
        end
    end
end

local function leaving_popup()
    for line in dump():gmatch('[^\n]+') do
        local x = line:match('box (%-?%d+),0 200x100')
        if x and tonumber(x) < 0 then return tonumber(x) end
    end
end

local function shrinking_client()
    for line in dump():gmatch('[^\n]+') do
        if line:match('^%s+%- w=') then
            local w, h = line:match('box %-?%d+,%-?%d+ (%d+)x(%d+)')
            if w and tonumber(w) > 0 and tonumber(w) < s.workarea.width
                and tonumber(h) > 0 and tonumber(h) < s.workarea.height then return true end
        end
    end
    return false
end

runner.run_async(function()
    local popup = awful.popup {
        screen = s, placement = awful.placement.top_left, visible = false, shadow = false,
        animation = {visible = {duration = 1, enter = 'slide_left', exit = 'slide_left'}},
        widget = capture.leaf_widget(200, 100, '#ff0000'),
    }
    assert(popup.animation.visible.enter == 'slide_left', 'popup did not forward animation')
    local policy_changes = 0
    popup:connect_signal('property::animation', function() policy_changes = policy_changes + 1 end)
    popup.visible = true
    async.sleep(.3)
    local x, _, w = box('POPUP')
    assert(x and x > -w and x < 0, 'popup did not slide in: ' .. dump())
    async.sleep(.9)
    x = box('POPUP')
    assert(x == 0, 'popup did not settle: ' .. dump())
    popup.visible = false
    async.sleep(.3)
    x = leaving_popup()
    assert(x and x > -200 and x < 0, 'popup did not slide out: ' .. dump())
    async.sleep(.9)
    assert(not leaving_popup() and not box('POPUP'), 'popup survived its exit: ' .. dump())

    for _, style in ipairs({'slide_right', 'slide_up', 'slide_down'}) do
        popup.animation = {visible = {duration = .2, enter = style, exit = style}}
        popup.visible = true
        async.sleep(.06)
        local px, py = box('POPUP')
        if style == 'slide_right' then
            assert(px > 0 and px < s.geometry.width, 'right slide ignored output edge: ' .. dump())
        elseif style == 'slide_down' then
            assert(py > 0 and py < s.geometry.height, 'down slide ignored output edge: ' .. dump())
        else
            assert(py > -100 and py < 0, 'up slide did not enter: ' .. dump())
        end
        async.sleep(.18)
        assert(box('POPUP') == 0 and select(2, box('POPUP')) == 0, 'slide did not settle')
        popup.visible = false
        async.sleep(.22)
    end
    assert(policy_changes == 3, 'popup did not forward policy changes')
    popup.animation = nil
    assert(popup.animation == nil and policy_changes == 4, 'popup did not clear its policy')
    local bar = wibox {screen = s, x = 0, y = 0, width = 120, height = 80,
        visible = false, shadow = false,
        animation = {visible = {duration = .2, enter = 'slide_left', exit = 'slide_left'}},
        widget = capture.leaf_widget(120, 80, '#00ff00')}
    assert(bar.animation and bar.animation.visible.duration == .2, 'wibox did not store animation')
    bar.visible = true
    async.sleep(.06)
    local bx = box('WIBOX')
    assert(bx and bx > -120 and bx < 0, 'wibox did not animate: ' .. dump())
    async.sleep(.18)
    assert(box('WIBOX') == 0, 'wibox did not settle')
    bar.visible = false
    bar = nil
    collectgarbage("collect")
    async.sleep(.22)

    beautiful.animation_appear_duration = 1
    beautiful.animation_disappear, beautiful.animation_disappear_duration = 'grow', .4
    beautiful.animation_tag_duration = .2
    ruled.client.append_rule {
        rule = {class = 'ENTRANCE_CLIENT'},
        properties = {animation = {appear = 'grow'}, border_width = 0, floating = false},
    }
    s.selected_tag.layout = awful.layout.suit.tile
    local report = os.tmpname()
    awful.spawn{binary, 'ENTRANCE_CLIENT', report, '0', 'ff0000cc', '0'}
    local c = assert(async.wait_for_client('ENTRANCE_CLIENT', 2))
    c.shadow = false
    async.sleep(.3)
    local _, _, width = box('CLIENT')
    assert(width and width > 0 and width < s.workarea.width, 'client did not grow on map: ' .. dump())
    async.sleep(.9)
    assert(select(3, box('CLIENT')) == s.workarea.width, 'client entrance did not settle: ' .. dump())
    local original = s.selected_tag
    local other = awful.tag.add('entrance-empty', {screen = s, layout = awful.layout.suit.tile})
    other:view_only()
    async.sleep(.1)
    assert(not box('CLIENT'), 'client remained declared after tag switch: ' .. dump())
    assert(shrinking_client(), 'client did not shrink on tag exit: ' .. dump())
    async.sleep(.2)
    original:view_only()
    async.sleep(.1)
    width = select(3, box('CLIENT'))
    assert(width and width > 0 and width < s.workarea.width, 'client did not grow on tag entry: ' .. dump())
    async.sleep(.2)
    assert(select(3, box('CLIENT')) == s.workarea.width, 'tag entrance did not settle')
    other:delete()
    c:kill()
    assert(async.wait_for_condition(function() return not c.valid end, 2, .01), 'client did not unmanage')
    c = nil
    collectgarbage("collect")
    async.sleep(.1)
    assert(shrinking_client(), 'client did not shrink on unmanage: ' .. dump())
    async.sleep(.4)
    assert(not shrinking_client(), 'client survived its departure')
    os.remove(report)

    -- Offset on a wibox, a client (floating and tiled), a screen-level ui.box,
    -- and a widget inside a 24 px wibox that must never draw outside it.
    beautiful.animation_appear_duration = nil
    beautiful.animation_disappear = nil
    beautiful.animation_disappear_duration = nil
    beautiful.animation_tag_duration = nil
    local wall = awful.wallpaper {screen = s, bg = '#202020'}
    local function read_file(path)
        local f = assert(io.open(path, 'r'))
        local text = f:read('*a')
        f:close()
        return text
    end
    local function configure_sizes(path)
        local result, last = {}, nil
        for line in read_file(path):gmatch('[^\n]+') do
            if line ~= last then result[#result + 1], last = line, line end
        end
        assert(#result > 0, 'empty configure history')
        return table.concat(result, '\n')
    end
    local function red(x, y)
        return (capture.read(surface(s.content), x, y))
    end
    local function conflict_warnings()
        local count = 0
        for line in read_file(assert(os.getenv('SOMEWM_TEST_LOG'))):gmatch('[^\n]+') do
            if line:find('conflict;', 1, true) then count = count + 1 end
        end
        return count
    end
    local function box_for(role, class)
        for line in dump():gmatch('[^\n]+') do
            if line:match('^%s*' .. role .. ' ') and (not class or line:find(class, 1, true)) then
                local bx, by, bw, bh = line:match('box (%-?%d+),(%-?%d+) (%d+)x(%d+)')
                if bx then return tonumber(bx), tonumber(by), tonumber(bw), tonumber(bh) end
            end
        end
    end

    -- 1. Wibox offset enter, exit, zero no-op, and slide conflict.
    local off_wb = wibox {screen = s, x = 200, y = 200, width = 120, height = 80,
        visible = false, ontop = true, shadow = false, bg = '#e0e0e0',
        animation = {duration = 1.5, easing = 'linear',
            enter = {offset = {x = -40, y = 60}}, exit = {offset = {x = 40, y = -60}}}}
    local t0 = GLib.get_monotonic_time()
    off_wb.visible = true
    assert(async.wait_for_condition(function()
        local bx, by = box_for('WIBOX')
        return bx and (bx < 200 or by > 200)
    end, 1, .01), 'wibox offset entrance did not start\n' .. dump())
    async.sleep(.35)
    local elapsed = (GLib.get_monotonic_time() - t0) / 1e6
    local wx, wy = box_for('WIBOX')
    local exp_x = 200 - 40 * math.max(0, 1 - elapsed / 1.5)
    local exp_y = 200 + 60 * math.max(0, 1 - elapsed / 1.5)
    assert(wx >= 160 and wx < 200 and wy > 200 and wy <= 260,
        string.format('wibox offset enter box %d,%d out of range\n%s', wx, wy, dump()))
    assert(math.abs(wx - exp_x) < 10 and math.abs(wy - exp_y) < 15,
        string.format('wibox offset enter %d,%d disagrees with expected %.1f,%.1f', wx, wy, exp_x, exp_y))
    assert(async.wait_for_condition(function()
        local bx, by = box_for('WIBOX')
        return bx == 200 and by == 200
    end, 2.5, .02), 'wibox offset enter did not settle')

    t0 = GLib.get_monotonic_time()
    off_wb.visible = false
    async.sleep(.35)
    elapsed = (GLib.get_monotonic_time() - t0) / 1e6
    local ex, ey = box_for('%-')
    assert(ex and ex > 200 and ex <= 240 and ey >= 140 and ey < 200,
        string.format('wibox offset exit box %s,%s out of range\n%s', tostring(ex), tostring(ey), dump()))
    assert(async.wait_for_condition(function() return not box_for('%-') end, 2.5, .02),
        'wibox offset exit did not finish')

    -- Zero offset does nothing.
    off_wb.animation = {duration = 1.5, easing = 'linear', enter = {offset = {x = 0, y = 0}}}
    off_wb.visible = true
    assert(async.wait_for_condition(function()
        local bx, by = box_for('WIBOX')
        return bx == 200 and by == 200
    end, .5, .02), 'zero offset did not snap')
    off_wb.animation = false
    off_wb.visible = false
    async.sleep(.05)

    -- Slide word + offset key warns and keeps slide.
    local warn_before = conflict_warnings()
    off_wb.animation = {duration = 1.5, easing = 'linear', enter = {'slide_left', offset = {x = 20}}}
    off_wb.visible = true
    async.sleep(.25)
    wx = box_for('WIBOX')
    assert(wx and wx < 0, 'slide_left + offset did not keep slide_left: x=' .. tostring(wx) .. '\n' .. dump())
    assert(conflict_warnings() == warn_before + 1, 'slide_left + offset did not warn once')
    off_wb.animation = false
    off_wb.visible = false
    async.sleep(.05)

    -- 2. Client offset (floating + tiled): moves drawn frame only; c:geometry() and configures stay settled.
    local function spawn_off(class, floating, anim)
        local props = {animation = anim, floating = floating, border_width = 0, shadow = false,
            titlebars_enabled = false}
        if floating then props.x, props.y, props.width, props.height = 300, 200, 200, 100 end
        ruled.client.append_rule {rule = {class = class}, properties = props}
        local paths = {os.tmpname(), os.tmpname(), os.tmpname()}
        awful.spawn{binary, class, paths[1], '200', 'ffe0e0e0', '100', '200', '100', '0', '0', paths[2], paths[3]}
        return assert(async.wait_for_client(class, 2)), paths
    end
    local function close_off(item, paths)
        item.animation = false
        item:kill()
        assert(async.wait_for_no_clients(2))
        for _, p in ipairs(paths) do os.remove(p) end
        async.sleep(.05)
    end
    local base_c, base_paths = spawn_off('OFFSET_BASE', true, false)
    async.sleep(.2)
    local base_geo, base_sizes = base_c:geometry(), configure_sizes(base_paths[3])
    close_off(base_c, base_paths)

    local fl_c, fl_paths = spawn_off('OFFSET_FLOAT', true,
        {duration = 1.5, easing = 'linear', appear = {offset = {x = -60, y = 40}}})
    t0 = GLib.get_monotonic_time()
    async.sleep(.35)
    elapsed = (GLib.get_monotonic_time() - t0) / 1e6
    local cx, cy = box_for('CLIENT', 'OFFSET_FLOAT')
    local fl_g = fl_c:geometry()
    assert(fl_g.x == base_geo.x and fl_g.y == base_geo.y
        and fl_g.width == base_geo.width and fl_g.height == base_geo.height,
        'offset changed floating client geometry')
    assert(cx and cx >= 240 and cx < 300 and cy > 200 and cy <= 240,
        string.format('floating client offset box %s,%s out of range\n%s', tostring(cx), tostring(cy), dump()))
    assert(async.wait_for_condition(function()
        local bx, by = box_for('CLIENT', 'OFFSET_FLOAT')
        return bx == 300 and by == 200
    end, 2.5, .02), 'floating client offset did not settle')
    assert(configure_sizes(fl_paths[3]) == base_sizes, 'floating client offset changed configure log')
    close_off(fl_c, fl_paths)

    -- Tiled client with offset: drawn frame moves, c:geometry() keeps settled workarea.
    local wa = s.workarea
    local tl_c, tl_paths = spawn_off('OFFSET_TILED', false,
        {duration = 1.5, easing = 'linear', appear = {offset = {y = 50}}})
    async.sleep(.35)
    local tx, ty = box_for('CLIENT', 'OFFSET_TILED')
    local tl_g = tl_c:geometry()
    assert(ty and ty > wa.y and ty <= wa.y + 50,
        string.format('tiled client offset y=%s expected in (%d, %d]\n%s', tostring(ty), wa.y, wa.y + 50, dump()))
    assert(tl_g.x == wa.x and tl_g.y == wa.y and tl_g.width == wa.width and tl_g.height == wa.height,
        string.format('tiled client offset changed c:geometry(): got %d,%d %dx%d want %d,%d %dx%d',
            tl_g.x, tl_g.y, tl_g.width, tl_g.height, wa.x, wa.y, wa.width, wa.height))
    close_off(tl_c, tl_paths)

    -- 3. Screen-level ui.box with offset.
    local box_ui = ui.box {parent = s, x = 600, y = 200, width = 80, height = 40, bg = '#e0e0e0',
        animation = {duration = 1.5, easing = 'linear', enter = {offset = {x = -40, y = 30}}}}
    async.sleep(.35)
    local uix, uiy = box_for('ui%.box')
    assert(uix and uix >= 560 and uix < 600 and uiy > 200 and uiy <= 230,
        string.format('ui.box offset box %s,%s out of range\n%s', tostring(uix), tostring(uiy), dump()))
    box_ui:detach()
    async.sleep(.05)

    -- 4. Widget enter/exit with offset = { y = 6 } inside a 24 px wibox: never draws outside the wibox.
    local w_pad = wibox.container.background(nil, '#202020')
    w_pad.forced_width, w_pad.forced_height = 80, 24
    local w_drift = wibox.container.background(nil, '#e0e0e0')
    w_drift.forced_width, w_drift.forced_height = 80, 24
    w_drift.animation = {duration = 1.0, easing = 'linear',
        enter = {opacity = 0, offset = {y = 6}}, exit = {opacity = 0, offset = {y = 6}}}
    local strip = wibox {screen = s, x = 400, y = 300, width = 200, height = 24,
        visible = true, ontop = true, shadow = false, bg = '#202020',
        widget = wibox.layout.fixed.horizontal(w_pad, w_drift)}
    assert(async.wait_for_condition(function() return red(520, 312) == 224 end, 2, .02),
        '24px wibox widget did not settle')
    local function assert_no_bleed(phase)
        local img = surface(s.content)
        for py = 324, 332 do
            for px = 480, 559, 10 do
                local r = capture.read(img, px, py)
                assert(r == 32, string.format('widget %s bled below 24px wibox at %d,%d: r=%d\n%s',
                    phase, px, py, r, dump()))
            end
        end
        for py = 294, 299 do
            local r = capture.read(img, 520, py)
            assert(r == 32, string.format('widget %s bled above 24px wibox at 520,%d: r=%d', phase, py, r))
        end
    end
    local function widget_y()
        for line in dump():gmatch('[^\n]+') do
            local bx, by = line:match('box (%-?%d+),(%-?%d+) 80x24')
            if bx and tonumber(bx) == 480 then return tonumber(by) end
        end
    end

    w_drift.visible = false
    local saw_exit_drift = false
    for _ = 1, 20 do
        async.sleep(.04)
        local wy_now = widget_y()
        if wy_now and wy_now > 300 and wy_now <= 306 then saw_exit_drift = true end
        assert_no_bleed('exit')
    end
    assert(saw_exit_drift, 'widget exit with offset = { y = 6 } never drifted\n' .. dump())
    assert(async.wait_for_condition(function()
        return not widget_y() and red(520, 312) == 32
    end, 2, .02), 'widget exit did not finish')

    w_drift.visible = true
    local saw_enter_drift = false
    for _ = 1, 20 do
        async.sleep(.04)
        local wy_now = widget_y()
        if wy_now and wy_now > 300 and wy_now <= 306 then saw_enter_drift = true end
        assert_no_bleed('enter')
    end
    assert(saw_enter_drift, 'widget enter with offset = { y = 6 } never drifted\n' .. dump())
    assert(async.wait_for_condition(function()
        return widget_y() == 300 and red(520, 312) == 224 and not dump():find('FADE_START', 1, true)
    end, 2, .02), 'widget enter did not settle or kept an overlay\n' .. dump())
    assert_no_bleed('settled')
    strip.visible = false
    wall:remove_screen(s)

    io.stderr:write('[PASS] popup slides, client appearance, tag entrances, and offsets\n')
    runner.done()
end)
