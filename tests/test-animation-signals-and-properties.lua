-- Tests animation::start and animation::end signals, widget position/fg/opacity
-- transitions, unified drawin config and theme defaults, and reduced_motion.
-- timeout: 45
local runner = require('_runner')
local async = require('_async')
local awful = require('awful')
local beautiful = require('beautiful')
local wibox = require('wibox')
local ui = require('ui')
local animation = require('somewm.animation')
local capture = require('_widget_capture')
local surface = require('gears.surface')
local s = screen[1]

local function dump()
    return awesome._clay_tree(s)
end

local function pixel(x, y)
    local shot = surface(s.content)
    local r, g, b, a = capture.read(shot, x, y)
    shot:finish()
    return r, g, b, a
end

runner.run_async(function()
    local wall = awful.wallpaper {screen = s, bg = '#000000'}
    mouse.coords {x = 1200, y = 700}

    -- 1. Widget position, fg, opacity, and animation::start / animation::end signals.
    local spacer = wibox.container.background(nil, '#000000')
    spacer.forced_width, spacer.forced_height = 20, 30

    local mover = wibox.container.background(nil, '#00ff00')
    mover.forced_width, mover.forced_height = 40, 30
    mover.animation = {duration = 1.0, properties = 'position', easing = 'linear'}
    local mover_starts, mover_ends = 0, 0
    mover:connect_signal('animation::start', function() mover_starts = mover_starts + 1 end)
    mover:connect_signal('animation::end', function() mover_ends = mover_ends + 1 end)

    local row = wibox.layout.fixed.horizontal(spacer, mover)
    local pos_wb = wibox {screen = s, x = 0, y = 0, width = 300, height = 30,
        visible = true, ontop = true, shadow = false, bg = '#000000', widget = row}
    assert(async.wait_for_condition(function()
        return dump():find('box 20,0 40x30', 1, true) ~= nil
    end, 2, 0.02), 'initial mover position did not settle')

    spacer.forced_width = 200
    async.sleep(0.35)
    local mover_x = tonumber(dump():match('wibox%.container%.background[^\n]-box (%d+),0 40x30'))
    assert(mover_x and mover_x > 20 and mover_x < 200,
        'widget position snapped instead of easing: x=' .. tostring(mover_x) .. '\n' .. dump())
    assert(mover_starts == 1 and mover_ends == 0, string.format(
        'widget mid-animation signals: starts=%d ends=%d, want 1 and 0', mover_starts, mover_ends))
    assert(async.wait_for_condition(function()
        return dump():find('box 200,0 40x30', 1, true) ~= nil and mover_ends == 1
    end, 2, 0.05), 'widget position did not settle or emit animation::end')
    async.sleep(0.2)
    assert(mover_starts == 1 and mover_ends == 1, string.format(
        'widget signals after one change: starts=%d ends=%d, want 1 and 1', mover_starts, mover_ends))
    pos_wb.visible = false

    -- 2. Widget opacity animation.
    local fader = wibox.container.background(nil, '#ffffff')
    fader.forced_width, fader.forced_height = 100, 60
    fader.opacity = 0.0
    fader.animation = {opacity = 1.0, easing = 'linear'}
    local op_wb = wibox {screen = s, x = 0, y = 100, width = 100, height = 60,
        visible = true, ontop = true, shadow = false, bg = '#000000', widget = fader}
    assert(async.wait_for_condition(function()
        return dump():find('box 0,100 100x60', 1, true) ~= nil and pixel(50, 130) <= 5
    end, 2, 0.02))

    fader.opacity = 1.0
    async.sleep(0.45)
    local r_mid = pixel(50, 130)
    assert(r_mid > 25 and r_mid < 230,
        'widget opacity did not interpolate: red=' .. tostring(r_mid) .. '\n' .. dump())
    assert(async.wait_for_condition(function() local r = pixel(50, 130); return r >= 250 end, 2, 0.05),
        'widget opacity did not settle')
    op_wb.visible = false

    -- 3. Widget fg (text color) animation.
    local tb = wibox.widget.textbox('█████')
    tb.font = 'sans 28'
    local fg_wrap = wibox.container.background(tb, '#000000', nil)
    fg_wrap.fg = '#202020'
    fg_wrap.animation = {fg = 1.0, easing = 'linear'}
    local fg_wb = wibox {screen = s, x = 0, y = 200, width = 200, height = 60,
        visible = true, ontop = true, shadow = false, bg = '#000000', widget = fg_wrap}
    local function max_box_red()
        local shot = surface(s.content)
        local best = 0
        for px = 5, 120, 5 do
            for py = 210, 250, 5 do
                local r = capture.read(shot, px, py)
                if r > best then best = r end
            end
        end
        shot:finish()
        return best
    end
    assert(async.wait_for_condition(function() local r = max_box_red(); return r >= 24 and r <= 40 end, 2, 0.05),
        'initial textbox fg did not draw: ' .. tostring(max_box_red()))

    fg_wrap.fg = '#e0e0e0'
    async.sleep(0.45)
    local fg_mid = max_box_red()
    assert(fg_mid > 45 and fg_mid < 210,
        'widget fg did not interpolate: red=' .. tostring(fg_mid))
    assert(async.wait_for_condition(function() return max_box_red() >= 215 end, 2, 0.05),
        'widget fg did not settle')
    fg_wb.visible = false

    -- 3b. A bordered background hands its fg policy to the text inside it.
    -- The background emits the signals, once, however many texts it holds.
    local edge_a, edge_b = wibox.widget.textbox('██'), wibox.widget.textbox('██')
    edge_a.font, edge_b.font = 'sans 28', 'sans 28'
    local edged = wibox.container.background(wibox.layout.fixed.horizontal(edge_a, edge_b), '#000000')
    edged.fg = '#202020'
    edged.border_width, edged.border_color = 2, '#000000'
    edged.animation = {fg = 1.0, easing = 'linear'}
    local edge_events = {}
    for name, widget in pairs {background = edged, first = edge_a, second = edge_b} do
        edge_events[name] = ''
        widget:connect_signal('animation::start', function() edge_events[name] = edge_events[name] .. 's' end)
        widget:connect_signal('animation::end', function() edge_events[name] = edge_events[name] .. 'e' end)
    end
    local function edge_text()
        return string.format('background=%s first=%s second=%s',
            edge_events.background, edge_events.first, edge_events.second)
    end
    local edge_wb = wibox {screen = s, x = 0, y = 200, width = 200, height = 60,
        visible = true, ontop = true, shadow = false, bg = '#000000', widget = edged}
    assert(async.wait_for_condition(function() local r = max_box_red(); return r >= 24 and r <= 40 end, 2, 0.05),
        'initial bordered fg did not draw: ' .. tostring(max_box_red()))
    edged.fg = '#e0e0e0'
    async.sleep(0.45)
    local edge_mid = max_box_red()
    assert(edge_mid > 45 and edge_mid < 210,
        'fg under a border did not interpolate: red=' .. tostring(edge_mid))
    assert(edge_events.background == 's',
        'bordered background did not emit one animation::start: ' .. edge_text())
    assert(async.wait_for_condition(function()
        return max_box_red() >= 215 and edge_events.background == 'se'
    end, 2, 0.05), 'bordered background did not emit animation::end: ' .. edge_text())
    async.sleep(0.2)
    assert(edge_events.background == 'se' and edge_events.first == '' and edge_events.second == '',
        'fg signals under a border went to the wrong widget: ' .. edge_text())
    edge_wb.visible = false

    -- 4. Unified panel config, beautiful.animation_panel_* defaults, signals, and reduced_motion.
    beautiful.animation_panel_duration = 1.0
    beautiful.animation_panel_enter = 'fade'
    beautiful.animation_panel_exit = 'fade'
    local panel_starts, panel_ends = 0, 0
    local panel = wibox {screen = s, x = 400, y = 100, width = 100, height = 80,
        visible = false, ontop = true, shadow = false, bg = '#ffffff'}
    panel:connect_signal('animation::start', function() panel_starts = panel_starts + 1 end)
    panel:connect_signal('animation::end', function() panel_ends = panel_ends + 1 end)

    panel.visible = true
    async.sleep(0.35)
    local pr = pixel(450, 140)
    assert(pr > 20 and pr < 235, 'panel theme default did not animate fade: ' .. tostring(pr))
    assert(panel_starts == 1 and panel_ends == 0, string.format(
        'panel mid-entrance signals: starts=%d ends=%d, want 1 and 0', panel_starts, panel_ends))

    -- Flipping reduced_motion mid-animation snaps immediately and emits animation::end.
    animation.reduced_motion = true
    assert(async.wait_for_condition(function()
        return pixel(450, 140) >= 250 and panel_ends == 1
    end, 1, 0.02), 'reduced_motion did not snap active panel animation and emit animation::end')
    async.sleep(0.2)
    assert(panel_starts == 1 and panel_ends == 1, string.format(
        'panel signals after the snap: starts=%d ends=%d, want 1 and 1', panel_starts, panel_ends))

    panel.visible = false
    async.sleep(0.1)
    animation.reduced_motion = false
    beautiful.animation_panel_duration = nil
    beautiful.animation_panel_enter = nil
    beautiful.animation_panel_exit = nil

    -- Unified panel shape directly on wibox (no visible = {...} wrapper required),
    -- including theme duration inheritance, exit signals, and enter = false suppression.
    beautiful.animation_panel_duration = 0.6
    local flat_starts, flat_ends = 0, 0
    local flat_panel = wibox {screen = s, x = 400, y = 100, width = 100, height = 80,
        visible = false, ontop = true, shadow = false, bg = '#ffffff',
        animation = {enter = 'fade', exit = 'fade', easing = 'linear'}}
    flat_panel:connect_signal('animation::start', function() flat_starts = flat_starts + 1 end)
    flat_panel:connect_signal('animation::end', function() flat_ends = flat_ends + 1 end)
    flat_panel.visible = true
    async.sleep(0.25)
    local pr2 = pixel(450, 140)
    assert(pr2 > 20 and pr2 < 235, 'unified drawin animation table did not fade with theme duration: ' .. tostring(pr2))
    assert(flat_starts == 1 and flat_ends == 0, string.format(
        'flat panel mid-entrance signals: starts=%d ends=%d, want 1 and 0', flat_starts, flat_ends))
    assert(async.wait_for_condition(function() return flat_ends == 1 end, 1.5, 0.02),
        'flat panel enter did not emit animation::end')
    flat_panel.visible = false
    assert(async.wait_for_condition(function() return flat_starts == 2 and flat_ends == 2 end, 1.5, 0.02),
        string.format('flat panel exit did not emit animation::start/end: starts=%d ends=%d',
            flat_starts, flat_ends))
    async.sleep(0.2)
    assert(flat_starts == 2 and flat_ends == 2, string.format(
        'flat panel signals after one show and one hide: starts=%d ends=%d, want 2 and 2',
        flat_starts, flat_ends))
    flat_panel.animation = {duration = 0.5, enter = false, exit = false}
    beautiful.animation_panel_duration = nil

    -- 5. Widget enter/exit on visible toggle (fade out and back in without fading parent wibox).
    local w_static = wibox.container.background(nil, '#00ff00')
    w_static.forced_width, w_static.forced_height = 80, 60
    local w_child = wibox.container.background(nil, '#ffffff')
    w_child.forced_width, w_child.forced_height = 80, 60
    w_child.animation = {duration = 0.8, enter = 'fade', exit = 'fade', easing = 'linear'}
    local w_ev_wb = wibox {screen = s, x = 600, y = 100, width = 160, height = 60,
        visible = true, ontop = true, shadow = false, bg = '#000000',
        widget = wibox.layout.fixed.horizontal(w_static, w_child)}
    assert(async.wait_for_condition(function() return pixel(720, 130) >= 250 end, 2, 0.02),
        'initial widget enter/exit child did not draw')
    w_child.visible = false
    async.sleep(0.35)
    local exit_r = pixel(720, 130)
    local _, static_g = pixel(640, 130)
    assert(exit_r > 20 and exit_r < 235, 'widget exit fade did not interpolate: ' .. tostring(exit_r))
    assert(static_g >= 250, 'widget exit fade leaked onto sibling/wibox: g=' .. tostring(static_g))
    assert(async.wait_for_condition(function() return pixel(720, 130) <= 5 end, 1.5, 0.02),
        'widget exit fade did not finish')
    w_child.visible = true
    async.sleep(0.35)
    local enter_r = pixel(720, 130)
    assert(enter_r > 20 and enter_r < 235, 'widget enter fade did not interpolate: ' .. tostring(enter_r))
    assert(async.wait_for_condition(function() return pixel(720, 130) >= 250 end, 1.5, 0.02),
        'widget enter fade did not settle')
    w_ev_wb.visible = false

    -- 5b. Exiting widgets with later siblings: each one fades where it stood,
    -- above the sibling that takes its slot. A scale word draws nothing on a
    -- widget, so the widget leaves at once.
    local function block(color, animation_policy)
        local w = wibox.container.background(nil, color)
        w.forced_width, w.forced_height = 80, 60
        w.animation = animation_policy
        return w
    end
    local fade = {duration = 0.8, enter = 'fade', exit = 'fade', easing = 'linear'}
    local first = block('#ffffff', fade)
    local second = block('#ffffff', fade)
    local scaled = block('#0000ff', {duration = 0.8, enter = 'scale', exit = 'scale', easing = 'linear'})
    local sib_wb = wibox {screen = s, x = 600, y = 400, width = 400, height = 60,
        visible = true, ontop = true, shadow = false, bg = '#000000',
        widget = wibox.layout.fixed.horizontal(block('#ff0000'), first, second, block('#00ff00'), scaled)}
    assert(async.wait_for_condition(function()
        local _, _, blue = pixel(960, 430)
        return pixel(720, 430) >= 250 and pixel(800, 430) >= 250 and blue >= 250
    end, 2, 0.02), 'sibling exit row did not draw')
    first.visible, second.visible, scaled.visible = false, false, false
    async.sleep(0.35)
    local first_r, first_g = pixel(720, 430)
    local second_r, second_g = pixel(800, 430)
    local _, _, scaled_b = pixel(960, 430)
    assert(first_r > 20 and first_r < 235 and first_g >= 250,
        string.format('first exiting widget is not fading above the sibling in its slot: r=%d g=%d', first_r, first_g))
    assert(second_r > 20 and second_r < 235 and second_g == second_r,
        string.format('second exiting widget is not fading where it stood: r=%d g=%d', second_r, second_g))
    assert(scaled_b <= 5, 'widget with a scale exit stayed drawn: b=' .. tostring(scaled_b))
    assert(async.wait_for_condition(function()
        local r, g = pixel(720, 430)
        return r <= 5 and g >= 250 and pixel(800, 430) <= 5
    end, 1.5, 0.02), 'sibling exits did not finish')
    sib_wb.visible = false

    -- 6. Layout-level duration eases sibling widget positions without per-child properties='position'.
    local l_spacer = wibox.container.background(nil, '#000000')
    l_spacer.forced_width, l_spacer.forced_height = 20, 30
    local l_child = wibox.container.background(nil, '#0000ff')
    l_child.forced_width, l_child.forced_height = 40, 30
    local l_row = wibox.layout.fixed.horizontal(l_spacer, l_child)
    l_row.animation = {duration = 0.8, easing = 'linear'}
    local l_wb = wibox {screen = s, x = 0, y = 300, width = 300, height = 30,
        visible = true, ontop = true, shadow = false, bg = '#000000', widget = l_row}
    assert(async.wait_for_condition(function()
        return dump():find('box 20,300 40x30', 1, true) ~= nil
    end, 2, 0.02), 'initial layout-animated child did not settle')
    l_spacer.forced_width = 200
    async.sleep(0.35)
    local lx = tonumber(dump():match('wibox%.container%.background[^\n]-box (%d+),300 40x30'))
    assert(lx and lx > 20 and lx < 200,
        'layout-level duration did not ease child position: x=' .. tostring(lx) .. '\n' .. dump())
    l_wb.visible = false

    -- 7. With motion off a change snaps and its object still emits one
    -- animation::start and one animation::end, in that order.
    local slow = {duration = 2, enter = 'fade', exit = 'fade', easing = 'linear'}
    local snap_prop = block('#ff0000', {bg = 2})
    local snap_once = block('#ff0000')
    local snap_vis = block('#ffffff', slow)
    local snap_wb = wibox {screen = s, x = 0, y = 500, width = 400, height = 60,
        visible = true, ontop = true, shadow = false, bg = '#000000',
        widget = wibox.layout.fixed.horizontal(snap_prop, snap_once, snap_vis)}
    local snap_panel = wibox {screen = s, x = 500, y = 500, width = 100, height = 60,
        visible = false, ontop = true, shadow = false, bg = '#ffffff'}
    snap_panel.animation = slow
    local snap_box = ui.box {parent = s, x = 700, y = 500, width = 80, height = 60, bg = '#202020',
        animation = {bg = 2}}
    local events = {}
    for name, object in pairs {prop = snap_prop, once = snap_once, vis = snap_vis,
            panel = snap_panel, box = snap_box} do
        events[name] = ''
        object:connect_signal('animation::start', function() events[name] = events[name] .. 's' end)
        object:connect_signal('animation::end', function() events[name] = events[name] .. 'e' end)
    end
    local function events_are(want)
        for _, got in pairs(events) do if got ~= want then return false end end
        return true
    end
    local function events_text()
        local parts = {}
        for name, got in pairs(events) do parts[#parts + 1] = name .. '=' .. got end
        table.sort(parts)
        return table.concat(parts, ' ')
    end
    assert(async.wait_for_condition(function()
        return pixel(40, 530) >= 250 and pixel(200, 530) >= 250
    end, 2, 0.02), 'motion-off row did not draw')
    async.sleep(0.1)
    for _, cause in ipairs {
        {'reduced_motion', function(off) animation.reduced_motion = off end},
        {'enabled = false', function(off) animation.enabled = not off end},
    } do
        local name, set_off = cause[1], cause[2]
        for key in pairs(events) do events[key] = '' end
        set_off(true)
        async.sleep(0.1)
        snap_prop.bg = '#0000ff'
        snap_once:animate {bg = '#0000ff', duration = 2}
        snap_vis.visible = false
        snap_panel.visible = true
        snap_box.bg = '#e0e0e0'
        -- Every duration is 2 s, so the end values within 0.5 s are a snap.
        assert(async.wait_for_condition(function()
            local prop_r, _, prop_b = pixel(40, 530)
            local once_r, _, once_b = pixel(120, 530)
            return events_are('se') and prop_r <= 5 and prop_b >= 250 and once_r <= 5 and once_b >= 250
                and pixel(200, 530) <= 5 and pixel(550, 530) >= 250
        end, 0.5, 0.02), name .. ': a snapped change did not emit start then end: ' .. events_text())
        snap_prop.bg = '#ff0000'
        snap_once:animate {bg = '#ff0000', duration = 2}
        snap_vis.visible = true
        snap_panel.visible = false
        snap_box.bg = '#202020'
        assert(async.wait_for_condition(function()
            return events_are('sese') and pixel(40, 530) >= 250 and pixel(120, 530) >= 250
                and pixel(200, 530) >= 250 and pixel(550, 530) <= 5
        end, 0.5, 0.02), name .. ': the reverse change did not emit start then end: ' .. events_text())
        async.sleep(0.3)
        assert(events_are('sese'), name .. ': extra signals after the snap: ' .. events_text())
        set_off(false)
        async.sleep(0.1)
    end

    -- A duration of 0 is no animation, and a property change during a mouse
    -- grab arrives every frame. Neither emits. An exit or an entrance during
    -- the grab still does.
    for key in pairs(events) do events[key] = '' end
    snap_prop.animation = {bg = 0}
    async.sleep(0.1)
    snap_prop.bg = '#0000ff'
    async.sleep(0.3)
    assert(events.prop == '', 'a duration of 0 emitted: ' .. events.prop)
    snap_prop.animation = {bg = 2}
    async.sleep(0.1)
    mousegrabber.run(function() return true end, 'left_ptr')
    async.sleep(0.1)
    snap_prop.bg = '#ff0000'
    assert(async.wait_for_condition(function() return pixel(40, 530) >= 250 end, 0.5, 0.02),
        'a change during a mouse grab did not snap')
    snap_vis.visible = false
    snap_panel.visible = true
    assert(async.wait_for_condition(function()
        return events.vis == 'se' and events.panel == 'se'
    end, 0.5, 0.02), 'an exit or entrance during a mouse grab did not emit: ' .. events_text())
    async.sleep(0.2)
    mousegrabber.stop()
    async.sleep(0.2)
    assert(events.prop == '', 'a change during a mouse grab emitted: ' .. events.prop)
    assert(events.vis == 'se' and events.panel == 'se',
        'extra signals after the mouse grab: ' .. events_text())
    snap_wb.visible, snap_panel.visible = false, false
    snap_box:detach()

    -- 8. A widget whose enter and exit policy is removed eases nothing after.
    local freed = block('#00ff00', {duration = 2, enter = 'fade', exit = 'fade'})
    local freed_wb = wibox {screen = s, x = 0, y = 600, width = 400, height = 60,
        visible = true, ontop = true, shadow = false, bg = '#000000',
        widget = wibox.layout.fixed.horizontal(freed)}
    assert(async.wait_for_condition(function()
        return dump():find('box 0,600 80x60', 1, true) ~= nil
    end, 2, 0.02), 'the widget with an enter policy did not settle')
    freed.animation = nil
    async.sleep(0.15)
    freed.forced_width = 200
    assert(async.wait_for_condition(function()
        return dump():find('box 0,600 200x60', 1, true) ~= nil
    end, 0.4, 0.02), 'a widget kept easing its box after its enter policy was removed\n' .. dump())
    freed_wb.visible = false

    wall:detach()
    io.stderr:write('[PASS] signals, widget position/fg/opacity, panel defaults, and reduced_motion\n')
    runner.done()
end)
