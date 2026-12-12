-- An animation table that is not a valid policy never raises and never blanks
-- a wibox: it warns, the object keeps the table, and nothing animates.
-- timeout: 40
local runner = require('_runner')
local async = require('_async')
local awful = require('awful')
local wibox = require('wibox')
local beautiful = require('beautiful')
local gdebug = require('gears.debug')
local capture = require('_widget_capture')
local surface = require('gears.surface')
local s = screen[1]

local function red(x, y)
    return (capture.read(surface(s.content), x, y))
end

local invalid = {
    {'easing word', function() return {duration = 2, enter = 'fade', easing = 'bouncy'} end},
    {'bezier out of range', function() return {duration = 2, enter = 'fade', easing = {2, 0, 0, 1}} end},
    {'negative delay', function() return {duration = 2, enter = 'fade', delay = -1} end},
    {'duration string', function() return {duration = 'slow', enter = 'fade'} end},
    {'enter word', function() return {duration = 2, enter = 'wobble'} end},
    {'word in an exit list', function() return {duration = 2, enter = 'fade', exit = {'fade', 'wobble'}} end},
    {'exit_order', function() return {duration = 2, enter = 'fade', exit_order = 'sideways'} end},
    {'word in visible', function() return {visible = {duration = 2, enter = 'wobble'}} end},
    {'metatable', function() return setmetatable({duration = 2, enter = 'fade'}, {}) end},
}
-- Valid on a widget, which names its own properties and has no visible key.
local invalid_on_a_wibox = {
    {'properties word', function() return {duration = 2, enter = 'fade', properties = 'shininess'} end},
    {'unknown key', function() return {duration = 2, enter = 'fade', wobble = 3} end},
    {'stagger', function() return {duration = 2, enter = 'fade', stagger = 0.1} end},
    {'flat tag_duration', function() return {duration = 2, enter = 'fade', tag_duration = 1} end},
}

runner.run_async(function()
    local wall = awful.wallpaper {screen = s, bg = '#000000'}
    mouse.coords {x = 1000, y = 600}

    -- A wibox.
    local panel = wibox {screen = s, x = 400, y = 200, width = 100, height = 80,
        visible = false, ontop = true, shadow = false, bg = '#ffffff'}
    local function shows_at_once(label)
        panel.visible = true
        assert(async.wait_for_condition(function() return red(450, 240) >= 250 end, 0.4, 0.02),
            label .. ': the wibox did not show at once, red=' .. red(450, 240))
        panel.visible = false
        assert(async.wait_for_condition(function() return red(450, 240) <= 5 end, 0.4, 0.02),
            label .. ': the wibox did not hide at once')
    end
    -- The check tells a policy from none: a valid one is still fading in.
    panel.animation = {duration = 2, enter = 'fade', easing = 'linear'}
    panel.visible = true
    async.sleep(0.4)
    local mid = red(450, 240)
    assert(mid > 20 and mid < 235, 'a valid wibox policy did not fade in: red=' .. mid)
    panel.animation = nil
    panel.visible = false
    async.sleep(0.2)
    -- Flat settings merge with visible, and visible wins on the same key.
    panel.animation = {duration = 2, easing = 'linear', enter = 'grow', visible = {enter = 'fade'}}
    panel.visible = true
    async.sleep(0.4)
    local merged_mid = red(450, 240)
    assert(merged_mid > 20 and merged_mid < 235,
        'visible beside flat keys did not merge and fade in: red=' .. merged_mid)
    panel.animation = nil
    panel.visible = false
    async.sleep(0.2)
    -- v2.1.2 ignored keys inside visible warn once and keep the rest of the policy.
    panel.animation = {visible = {duration = 2, enter = 'fade', easing = 'linear',
        tag_duration = 1, tag_exit = 'fade'}}
    panel.visible = true
    async.sleep(0.4)
    local compat_mid = red(450, 240)
    assert(compat_mid > 20 and compat_mid < 235,
        'visible with v2.1.2 ignored keys did not fade in: red=' .. compat_mid)
    panel.animation = nil
    panel.visible = false
    async.sleep(0.2)
    for _, list in ipairs {invalid, invalid_on_a_wibox} do
        for _, case in ipairs(list) do
            local value = case[2]()
            local ok, err = pcall(function() panel.animation = value end)
            assert(ok, 'wibox ' .. case[1] .. ' raised: ' .. tostring(err))
            assert(panel.animation == value, 'wibox ' .. case[1] .. ': the table was not kept')
            shows_at_once('wibox ' .. case[1])
        end
    end
    panel.animation = nil

    -- A widget. A setting from a refused table that reached the frame would
    -- blank the whole wibox, so the sibling must stay drawn.
    local child = wibox.container.background(nil, '#ff0000')
    child.forced_width, child.forced_height = 40, 30
    local sibling = wibox.container.background(nil, '#ffffff')
    sibling.forced_width, sibling.forced_height = 40, 30
    local host = wibox {screen = s, x = 0, y = 0, width = 200, height = 30, visible = true,
        ontop = true, shadow = false, bg = '#000000',
        widget = wibox.layout.fixed.horizontal(child, sibling)}
    local function host_drawn()
        return async.wait_for_condition(function() return red(20, 15) >= 250 and red(60, 15) >= 250 end, 0.4, 0.02)
    end
    assert(host_drawn(), 'the host wibox did not draw')
    for _, case in ipairs(invalid) do
        -- A policy the widget had before leaves a record that the next word reads.
        child.animation = {bg = 1}
        async.sleep(0.1)
        child.animation = nil
        async.sleep(0.05)
        local value = case[2]()
        local ok, err = pcall(function() child.animation = value end)
        assert(ok, 'widget ' .. case[1] .. ' raised: ' .. tostring(err))
        assert(child.animation == value, 'widget ' .. case[1] .. ': the table was not kept')
        async.sleep(0.15)
        assert(host_drawn(), 'widget ' .. case[1] .. ' blanked its wibox')
        local dump = awesome._clay_tree(s)
        assert(dump:find('40x30', 1, true), 'widget ' .. case[1] .. ' left the tree\n' .. dump)
    end
    child.animation = nil

    -- An easing function passes assignment and fails when the frame samples
    -- it. The wibox stays drawn and the widget eases on the default curve.
    for label, easing in pairs {
        ['raises'] = function() error('boom') end,
        ['returns a string'] = function() return 'fast' end,
    } do
        child.animation = {bg = 1, easing = easing}
        async.sleep(0.15)
        assert(host_drawn(), 'an easing function that ' .. label .. ' blanked its wibox')
        child.bg = '#000000'
        async.sleep(0.4)
        local mid = red(20, 15)
        assert(mid > 20 and mid < 235, 'an easing function that ' .. label
            .. ' stopped the animation: red=' .. mid)
        assert(red(60, 15) >= 250, 'an easing function that ' .. label .. ' blanked the sibling')
        child.animation = nil
        child.bg = '#ff0000'
        async.sleep(0.1)
    end

    -- A theme value the frame cannot read is ignored with one warning that
    -- names the key. It never blanks a wibox and never stops an entrance.
    local warnings = {}
    local print_warning = gdebug.print_warning
    gdebug.print_warning = function(message) warnings[#warnings + 1] = message end
    local function warned(key)
        local count = 0
        for _, message in ipairs(warnings) do
            if message:find('beautiful.' .. key .. ' is not valid', 1, true) then count = count + 1 end
        end
        return count
    end
    for _, case in ipairs {
        {'animation_easing', 'bouncy', {bg = 1}},
        {'animation_delay', -1, {bg = 1}},
        {'animation_widget_easing', {2, 0, 0, 1}, {bg = 1}},
        -- The theme supplies a duration only to a policy that gives none.
        {'animation_bg_duration', -3, {properties = 'bg'}},
    } do
        child.animation = case[3]
        async.sleep(0.1)
        beautiful[case[1]] = case[2]
        child.bg = child.bg == '#ff0000' and '#fe0000' or '#ff0000'
        async.sleep(0.15)
        assert(host_drawn(), 'beautiful.' .. case[1] .. ' blanked a wibox')
        child.bg = child.bg == '#ff0000' and '#fe0000' or '#ff0000'
        async.sleep(0.15)
        assert(warned(case[1]) == 1, 'beautiful.' .. case[1] .. ' warned ' .. warned(case[1]) .. ' times')
        beautiful[case[1]] = nil
    end
    child.animation = nil
    host.visible = false
    for _, case in ipairs {
        {'animation_panel_enter', 'wobble'},
        {'animation_panel_exit', {'fade', 'wobble'}},
        {'animation_panel_properties', 'shininess'},
    } do
        beautiful.animation_panel_duration = 2
        beautiful[case[1]] = case[2]
        shows_at_once('beautiful.' .. case[1])
        assert(warned(case[1]) == 1, 'beautiful.' .. case[1] .. ' warned ' .. warned(case[1]) .. ' times')
        beautiful[case[1]] = nil
    end
    -- The rest of a theme still applies beside the ignored value.
    beautiful.animation_panel_enter = 'fade'
    beautiful.animation_panel_easing = 'bouncy'
    panel.visible = true
    async.sleep(0.4)
    mid = red(450, 240)
    assert(mid > 20 and mid < 235, 'a bad theme easing stopped the theme entrance: red=' .. mid)
    beautiful.animation_panel_duration, beautiful.animation_panel_enter = nil, nil
    beautiful.animation_panel_easing = nil
    panel.visible = false
    gdebug.print_warning = print_warning

    wall:detach()
    runner.done()
end)
