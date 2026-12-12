-- timeout: 45
local runner = require('_runner')
local async = require('_async')
local awful = require('awful')
local beautiful = require('beautiful')
local ruled = require('ruled')
local wibox = require('wibox')
local GLib = require('lgi').GLib
local capture = require('_widget_capture')
local surface = require('gears.surface')
local utils = require('_utils')
local binary = assert(utils.binary_or_skip('./build-test/test-transient-client'))
local s = screen[1]

local function dump()
    local text = awesome._clay_tree(s)
    return text
end

local function alpha(role, x, y)
    for line in dump():gmatch('[^\n]+') do
        local bx, by, bw, bh = line:match('box (%-?%d+),(%-?%d+) (%d+)x(%d+)')
        local inside = not x or bx and x >= tonumber(bx) and x < tonumber(bx) + tonumber(bw)
            and y >= tonumber(by) and y < tonumber(by) + tonumber(bh)
        if inside and line:match('^%s*' .. role .. ' ') then
            return tonumber(line:match('fade_alpha ([%d.]+)')) or 0
        end
    end
    error('missing ' .. role .. ': ' .. dump())
end

local function pixels(x, y)
    local r, g, b = capture.read(surface(s.content), x, y)
    local values = {r, g, b}
    if utils.is_headless() then
        local path, done, data, failure = os.tmpname(), false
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
        local width, header = data:match('^P6%s+(%d+)%s+%d+%s+255%s()')
        assert(width, 'grim did not produce P6')
        local offset = header + (y * tonumber(width) + x) * 3
        for channel = 0, 2 do values[#values + 1] = data:byte(offset + channel) end
    end
    return values
end

local function intermediate(role, x, y, opacity)
    local before = alpha(role, x, y)
    assert(before > 0 and before < 1, 'fade alpha did not interpolate: ' .. before)
    local values = pixels(x, y)
    local after = alpha(role, x, y)
    local low = 32 + 192 * opacity * (1 - math.max(before, after))
    local high = 32 + 192 * opacity * (1 - math.min(before, after))
    for _, value in ipairs(values) do
        assert(value > 32 and value < 32 + 192 * opacity, 'pixel did not fade: ' .. value .. '\n' .. dump())
        assert(value >= low - 3 and value <= high + 3,
            'pixel disagrees with dump alpha: ' .. value .. ' expected ' .. low .. '..' .. high .. '\n' .. dump())
    end
end

local function exact(x, y, expected)
    for _, value in ipairs(pixels(x, y)) do assert(value == expected, 'pixel did not settle: ' .. value) end
end

runner.run_async(function()
    local wall = awful.wallpaper {screen = s, bg = '#202020'}
    mouse.coords{x = 1200, y = 650}
    local popup = awful.popup {
        screen = s, placement = awful.placement.top_left, visible = false, shadow = false, bg = "#00000000",
        animation = {visible = {duration = 1, enter = 'fade', exit = 'fade'}},
        widget = capture.leaf_widget(200, 100, '#e0e0e0'),
    }
    async.sleep(.1)
    exact(20, 20, 32)
    popup.visible = true
    async.sleep(.3)
    intermediate('POPUP', 20, 20, 1)
    async.sleep(.9)
    exact(20, 20, 224)
    assert(alpha('POPUP') == 0, 'entrance alpha did not settle')
    popup.visible = false
    async.sleep(.3)
    intermediate('%-', 20, 20, 1)
    async.sleep(.9)
    exact(20, 20, 32)
    assert(not dump():match('POPUP screen'), 'popup survived its fade exit')

    popup.animation = {visible = {duration = .25, enter = 'fade', exit = 'fade'}}
    popup.opacity = .5
    popup.visible = true
    async.sleep(.08)
    intermediate('POPUP', 20, 20, .5)
    async.sleep(.22)
    exact(20, 20, 128)
    popup.visible = false
    async.sleep(.3)

    local bar = wibox {screen = s, x = 500, y = 0, width = 120, height = 60,
        visible = false, shadow = false, bg = '#00000000',
        animation = {visible = {duration = .25, enter = 'fade', exit = 'fade'}},
        widget = capture.leaf_widget(120, 60, '#e0e0e0')}
    bar.visible = true
    async.sleep(.08)
    intermediate('WIBOX', 520, 20, 1)
    async.sleep(.22)
    exact(520, 20, 224)
    bar.visible = false
    async.sleep(.08)
    intermediate('%-', 520, 20, 1)
    async.sleep(.22)
    exact(520, 20, 32)

    beautiful.shadow_enabled, beautiful.shadow_drawin_enabled = true, true
    beautiful.shadow_radius, beautiful.shadow_spread = 12, 0
    beautiful.shadow_offset_x, beautiful.shadow_offset_y = 0, 0
    beautiful.shadow_opacity, beautiful.shadow_color = .75, '#000000'
    awesome.shadow_reload()
    bar.shadow = true
    -- Long enough that a stalled runner cannot skip the middle; the sample
    -- polls each frame instead of trusting a fixed delay.
    bar.animation = {visible = {duration = 2, enter = 'fade'}}
    bar.visible = true
    local shadow_alpha
    assert(async.wait_for_condition(function()
        local ok, value = pcall(alpha, 'WIBOX', 520, 20)
        shadow_alpha = ok and value or shadow_alpha
        return ok and value > .2 and value < .8
    end, 2, .01), 'shadow alpha did not interpolate: ' .. tostring(shadow_alpha))
    local shadow_mid = pixels(621, 30)
    local shadow_after = alpha('WIBOX', 520, 20)
    assert(async.wait_for_condition(function()
        local ok, value = pcall(alpha, 'WIBOX', 520, 20)
        return ok and value == 0
    end, 4, .02),
        'shadow fade did not settle')
    local shadow_final = pixels(621, 30)
    for i, value in ipairs(shadow_mid) do
        -- The CPU capture is immediate; grim can capture a later animation frame.
        if i <= 3 then
            assert(shadow_final[i] < value and value < 32, 'shadow did not fade: mid=' .. value .. ' final=' .. shadow_final[i] .. ' alpha=' .. shadow_alpha .. '\n' .. dump())
        end
        local low = 32 + (shadow_final[i] - 32) * (1 - math.min(shadow_alpha, shadow_after))
        local high = 32 + (shadow_final[i] - 32) * (1 - math.max(shadow_alpha, shadow_after))
        assert(value >= low - 3 and value <= high + 3,
            'shadow pixel disagrees with fade alpha: ' .. value .. ' expected ' .. low .. '..' .. high .. '\n' .. dump())
    end
    bar.visible = false
    async.sleep(.1)

    beautiful.animation_appear_duration = 1
    ruled.client.append_rule {
        rule = {class = 'FADE_CLIENT'},
        properties = {animation = {appear = 'fade'}, floating = true, border_width = 0,
            shadow = false, x = 300, y = 100, width = 200, height = 100},
    }
    local report = os.tmpname()
    awful.spawn{binary, 'FADE_CLIENT', report, '0', 'ffe0e0e0', '0'}
    local c = assert(async.wait_for_client('FADE_CLIENT', 2))
    async.sleep(.3)
    local geometry = c:geometry()
    intermediate('CLIENT', geometry.x + 20, geometry.y + 20, 1)
    async.sleep(.9)
    exact(geometry.x + 20, geometry.y + 20, 224)
    assert(alpha('CLIENT') == 0, 'client entrance alpha did not settle')
    c:kill()
    os.remove(report)
    async.sleep(.05)
    beautiful.animation_appear_duration = nil
    beautiful.animation_tag_duration = 1
    beautiful.animation_disappear_duration = 1
    s.selected_tag.layout = awful.layout.suit.tile
    local home = s.selected_tag
    home.gap = 7
    local away = awful.tag.add('fade-away', {screen = s, layout = awful.layout.suit.tile})
    local function chrome_client(class, animation)
        ruled.client.append_rule {
            rule = {class = class},
            properties = {animation = animation, floating = false, border_width = 0, shadow = false},
        }
        local path = os.tmpname()
        awful.spawn{binary, class, path, '0', 'ffe0e0e0', '0', '0', '0', '16'}
        local item = assert(async.wait_for_client(class, 2))
        assert(async.wait_for_condition(function() return awesome._clay_tree(s):match('CHROME ') end, 1, .01),
            'client frame did not hold chrome: ' .. dump())
        io.stderr:write('[PASS] chrome client before exit\n', dump(), '\n')
        local box = item:geometry()
        exact(box.x + 20, box.y + 20, 224)
        return item, path, box.x + 20, box.y + 20
    end
    local tagged, tag_report, tx, ty = chrome_client('FADE_TAG', {tag = 'fade'})
    away:view_only()
    async.sleep(.3)
    local exiting = alpha('%-')
    assert(exiting > 0 and exiting < 1, 'tag exit alpha did not interpolate: ' .. exiting)
    async.sleep(.9)
    assert(not dump():match('^%s*%- ') and not dump():match('\n%s*%- '), 'tag exit remained in dump')
    home:view_only()
    async.sleep(.3)
    intermediate('CLIENT', tx, ty, 1)
    async.sleep(.9)
    exact(tx, ty, 224)
    tagged.floating = true
    tagged:geometry{width = 1248, height = 688}
    assert(async.wait_for_condition(function() return not awesome._clay_tree(s):match('CHROME ') end, 2, .01),
        'client did not become plain: ' .. dump())
    async.sleep(.3)
    local plain = dump()
    assert(not plain:match('CHROME '), 'client did not become plain: ' .. plain)
    assert(not plain:match('\n%s*%- w='), 'ghost exit remained: ' .. plain)
    local _, clients = plain:gsub('\n%s*CLIENT ', '')
    assert(clients == 1, 'expected one client, got ' .. clients .. ': ' .. plain)
    tagged:kill()
    os.remove(tag_report)
    async.sleep(.05)
    local departing, exit_report = chrome_client('FADE_DISAPPEAR', {disappear = 'fade'})
    departing:kill()
    async.sleep(.3)
    exiting = alpha('%-')
    assert(exiting > 0 and exiting < 1, 'disappear alpha did not interpolate: ' .. exiting)
    async.sleep(.9)
    assert(not dump():match('^%s*%- ') and not dump():match('\n%s*%- '), 'client exit remained in dump')
    assert(#client.get() == 0, 'client survived unmanage')
    os.remove(exit_report)
    away:delete()

    -- Value-based opacity on a wibox, a client, and a widget (linear easing).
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

    -- Wibox with enter/exit opacity = 0.5 (linear, 1.5s).
    bar.shadow = false
    bar.animation = {duration = 1.5, easing = 'linear', enter = {opacity = 0.5}, exit = {opacity = 0.5}}
    local t0 = GLib.get_monotonic_time()
    bar.visible = true
    assert(async.wait_for_condition(function()
        local ok, a = pcall(alpha, 'WIBOX', 520, 20)
        return ok and a > 0
    end, 1, .01), 'wibox opacity = 0.5 entrance did not start\n' .. dump())
    async.sleep(.35)
    local elapsed = (GLib.get_monotonic_time() - t0) / 1e6
    local a_before = alpha('WIBOX', 520, 20)
    local expected_a = 0.5 * math.max(0, 1 - elapsed / 1.5)
    assert(a_before > 0.1 and a_before <= 0.5,
        string.format('wibox opacity = 0.5 alpha out of half range: got %.4f\n%s', a_before, dump()))
    assert(math.abs(a_before - expected_a) < 0.15,
        string.format('wibox opacity = 0.5 alpha %.4f disagrees with expected %.4f (t=%.3f)',
            a_before, expected_a, elapsed))
    intermediate('WIBOX', 520, 20, 1)
    assert(async.wait_for_condition(function()
        local ok, a = pcall(alpha, 'WIBOX', 520, 20)
        return ok and a == 0
    end, 2.5, .02), 'wibox opacity = 0.5 entrance did not settle')
    exact(520, 20, 224)
    assert(not dump():find('FADE_START', 1, true), 'settled wibox kept an overlay in the dump\n' .. dump())

    t0 = GLib.get_monotonic_time()
    bar.visible = false
    assert(async.wait_for_condition(function()
        local ok, a = pcall(alpha, '%-', 520, 20)
        return ok and a > 0
    end, 1, .01), 'wibox opacity = 0.5 exit did not start\n' .. dump())
    async.sleep(.35)
    elapsed = (GLib.get_monotonic_time() - t0) / 1e6
    local exit_a = alpha('%-', 520, 20)
    local expected_exit_a = 0.5 * math.min(1, elapsed / 1.5)
    assert(exit_a > 0 and exit_a < 0.4,
        string.format('wibox opacity = 0.5 exit alpha out of range: got %.4f\n%s', exit_a, dump()))
    assert(math.abs(exit_a - expected_exit_a) < 0.15,
        string.format('wibox opacity = 0.5 exit alpha %.4f disagrees with expected %.4f (t=%.3f)',
            exit_a, expected_exit_a, elapsed))
    assert(async.wait_for_condition(function()
        return not dump():match('\n%s*%- ')
    end, 2.5, .02), 'wibox opacity = 0.5 exit did not finish')
    exact(520, 20, 32)

    -- opacity = 1 is accepted and does nothing.
    local function red(x, y)
        return (capture.read(surface(s.content), x, y))
    end
    bar.animation = {duration = 1.5, easing = 'linear', enter = {opacity = 1}, exit = {opacity = 1}}
    bar.visible = true
    assert(async.wait_for_condition(function()
        return red(520, 20) == 224
    end, .5, .02), 'wibox opacity = 1 did not snap')
    assert(not dump():find('FADE_START', 1, true), 'opacity = 1 emitted an overlay\n' .. dump())
    bar.visible = false
    assert(async.wait_for_condition(function()
        return red(520, 20) == 32
    end, .5, .02), 'wibox opacity = 1 exit did not snap')

    -- Client with appear = { opacity = 0.5 } vs unanimated baseline.
    beautiful.animation_tag_duration = nil
    beautiful.animation_disappear_duration = nil
    local function spawn_opacity_client(class, anim)
        ruled.client.append_rule {
            rule = {class = class},
            properties = {animation = anim, floating = true, border_width = 0, shadow = false,
                titlebars_enabled = false, x = 300, y = 100, width = 200, height = 100},
        }
        local paths = {os.tmpname(), os.tmpname(), os.tmpname()}
        awful.spawn{binary, class, paths[1], '200', 'ffe0e0e0', '100', '200', '100', '0', '0', paths[2], paths[3]}
        return assert(async.wait_for_client(class, 2)), paths
    end
    local function close_opacity_client(item, paths)
        item.animation = false
        item:kill()
        assert(async.wait_for_no_clients(2))
        for _, p in ipairs(paths) do os.remove(p) end
        async.sleep(.05)
    end
    local base_c, base_paths = spawn_opacity_client('OPACITY_BASE', false)
    async.sleep(.2)
    local base_geo, base_sizes = base_c:geometry(), configure_sizes(base_paths[3])
    close_opacity_client(base_c, base_paths)

    local op_c, op_paths = spawn_opacity_client('OPACITY_VAL',
        {duration = 1.5, easing = 'linear', appear = {opacity = 0.5}})
    local c_t0 = GLib.get_monotonic_time()
    async.sleep(.35)
    local c_elapsed = (GLib.get_monotonic_time() - c_t0) / 1e6
    local cg = op_c:geometry()
    assert(cg.x == base_geo.x and cg.y == base_geo.y and cg.width == base_geo.width and cg.height == base_geo.height,
        'opacity value changed client geometry')
    local c_alpha = alpha('CLIENT', cg.x + 20, cg.y + 20)
    local c_expected = 0.5 * math.max(0, 1 - c_elapsed / 1.5)
    assert(c_alpha > 0.1 and c_alpha <= 0.5,
        string.format('client opacity = 0.5 alpha out of half range: got %.4f\n%s', c_alpha, dump()))
    assert(math.abs(c_alpha - c_expected) < 0.15,
        string.format('client opacity = 0.5 alpha %.4f disagrees with expected %.4f', c_alpha, c_expected))
    intermediate('CLIENT', cg.x + 20, cg.y + 20, 1)
    assert(async.wait_for_condition(function()
        local ok, a = pcall(alpha, 'CLIENT', cg.x + 20, cg.y + 20)
        return ok and a == 0
    end, 2.5, .02), 'client opacity = 0.5 entrance did not settle')
    exact(cg.x + 20, cg.y + 20, 224)
    assert(not dump():find('FADE_START', 1, true), 'settled client kept an overlay in the dump\n' .. dump())
    assert(configure_sizes(op_paths[3]) == base_sizes,
        'client opacity value changed configure log: ' .. read_file(op_paths[3]) .. ' vs ' .. base_sizes)
    close_opacity_client(op_c, op_paths)

    -- Widget with enter/exit opacity = 0.5 (linear, 1.2s).
    local w_static = wibox.container.background(nil, '#202020')
    w_static.forced_width, w_static.forced_height = 80, 60
    local w_child = wibox.container.background(nil, '#e0e0e0')
    w_child.forced_width, w_child.forced_height = 80, 60
    w_child.animation = {duration = 1.2, easing = 'linear', enter = {opacity = 0.5}, exit = {opacity = 0.5}}
    local w_host = wibox {screen = s, x = 500, y = 200, width = 160, height = 60,
        visible = true, ontop = true, shadow = false, bg = '#202020',
        widget = wibox.layout.fixed.horizontal(w_static, w_child)}
    assert(async.wait_for_condition(function() return red(620, 230) == 224 end, 2, .02),
        'widget did not settle')
    local wt0 = GLib.get_monotonic_time()
    w_child.visible = false
    async.sleep(.4)
    local welapsed = (GLib.get_monotonic_time() - wt0) / 1e6
    local w_exit_px = red(620, 230)
    local w_exit_exp = 32 + 192 * (1 - 0.5 * math.min(1, welapsed / 1.2))
    assert(w_exit_px >= 124 and w_exit_px < 222,
        string.format('widget opacity = 0.5 exit pixel out of range: got %d (expected ~%.1f)', w_exit_px, w_exit_exp))
    assert(math.abs(w_exit_px - w_exit_exp) < 28,
        string.format('widget opacity = 0.5 exit pixel %d disagrees with expected %.1f', w_exit_px, w_exit_exp))
    assert(async.wait_for_condition(function()
        return not dump():find('FADE_START', 1, true) and red(620, 230) == 32
    end, 2, .02), 'widget opacity = 0.5 exit did not finish')
    wt0 = GLib.get_monotonic_time()
    w_child.visible = true
    async.sleep(.3)
    welapsed = (GLib.get_monotonic_time() - wt0) / 1e6
    local w_enter_px = red(620, 230)
    local w_enter_exp = 32 + 192 * (0.5 + 0.5 * math.min(1, welapsed / 1.2))
    assert(w_enter_px >= 124 and w_enter_px < 222,
        string.format('widget opacity = 0.5 enter pixel out of half range: got %d (expected ~%.1f)', w_enter_px, w_enter_exp))
    assert(math.abs(w_enter_px - w_enter_exp) < 28,
        string.format('widget opacity = 0.5 enter pixel %d disagrees with expected %.1f', w_enter_px, w_enter_exp))
    assert(async.wait_for_condition(function()
        return red(620, 230) == 224 and not dump():find('FADE_START', 1, true)
    end, 2, .02), 'widget opacity = 0.5 enter did not settle or kept an overlay\n' .. dump())
    w_host.visible = false

    wall:remove_screen(s)
    runner.done()
end)
