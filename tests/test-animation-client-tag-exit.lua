-- timeout: 60
local runner = require('_runner')
local async = require('_async')
local awful = require('awful')
local beautiful = require('beautiful')
local ruled = require('ruled')
local capture = require('_widget_capture')
local surface = require('gears.surface')
local GLib = require('lgi').GLib
local utils = require('_utils')
local binary = assert(utils.binary_or_skip('./build-test/test-transient-client'))
local s = screen[1]

local BG = 32       -- #202020
local CONTENT = 224 -- #e0e0e0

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

local function exiting_box()
    local line = exiting_line()
    if not line then return nil end
    local bx, by, bw, bh = line:match('box (%-?%d+),(%-?%d+) (%d+)x(%d+)')
    if bx then return tonumber(bx), tonumber(by), tonumber(bw), tonumber(bh) end
end

local function spawn_client(class, props, color_arg)
    ruled.client.append_rule {rule = {class = class}, properties = props}
    local report = os.tmpname()
    awful.spawn{binary, class, report, '0', color_arg or 'ffe0e0e0', '0'}
    local c = assert(async.wait_for_client(class, 2))
    return c, report
end

runner.run_async(function()
    local wall = awful.wallpaper {screen = s, bg = '#202020'}
    mouse.coords{x = 1200, y = 650}
    local home = s.selected_tag
    home.layout = awful.layout.suit.tile
    local away = awful.tag.add('tag-exit-away', {screen = s, layout = awful.layout.suit.tile})
    local duration = 1.6

    -- Case 1: floating client with shadow on tag switch (fade exit/enter).
    beautiful.shadow_enabled = true
    beautiful.shadow_radius, beautiful.shadow_spread = 12, 0
    beautiful.shadow_offset_x, beautiful.shadow_offset_y = 0, 0
    beautiful.shadow_opacity, beautiful.shadow_color = 0.75, '#000000'
    awesome.shadow_reload()

    local c1, r1 = spawn_client('TAG_EXIT_FLOAT', {
        floating = true, border_width = 0, shadow = true, titlebars_enabled = false,
        x = 200, y = 120, width = 200, height = 140,
        animation = {easing = 'linear', tag = {duration = duration, exit = 'fade', enter = 'fade'}},
    })
    assert(async.wait_for_condition(function()
        return read_rgb(300, 190) == CONTENT and read_rgb(404, 190) < BG
    end, 2, .02), 'floating tag-exit client did not paint content and shadow')
    local content_before = read_rgb(300, 190)
    local shadow_before = read_rgb(404, 190)

    local t0 = GLib.get_monotonic_time()
    away:view_only()
    local seq, prev, quiet = {}, nil, 0
    local checked_mid = false
    while quiet < 150 do
        local v = read_rgb(404, 190)
        if prev == nil then
            seq[1], prev = v, v
        elseif v ~= prev then
            seq[#seq + 1] = v
            assert(v >= prev - 1,
                string.format('case 1 tag exit shadow darkened at exit end: %s', table.concat(seq, ' ')))
            prev = v
            quiet = 0
        else
            quiet = quiet + 1
        end
        if not checked_mid then
            local a_before = exiting_alpha()
            if a_before and a_before > 0.25 and a_before < 0.75 then
                local elapsed = (GLib.get_monotonic_time() - t0) / 1e6
                local mid_c = read_rgb(300, 190)
                local mid_s = read_rgb(404, 190)
                local a_after = exiting_alpha() or a_before
                local exp_a = math.min(1, elapsed / duration)
                assert(math.abs(a_before - exp_a) < 0.25,
                    string.format('case 1 alpha %.3f disagrees with elapsed %.3f (expected %.3f)',
                        a_before, elapsed, exp_a))
                local c_low = BG + (content_before - BG) * (1 - math.max(a_before, a_after))
                local c_high = BG + (content_before - BG) * (1 - math.min(a_before, a_after))
                assert(mid_c >= c_low - 6 and mid_c <= c_high + 6,
                    string.format('case 1 tag exit content wrong: got %d expected %.1f..%.1f (alpha %.3f..%.3f)\n%s',
                        mid_c, c_low, c_high, a_before, a_after, dump()))
                local s_low = BG + (shadow_before - BG) * (1 - math.min(a_before, a_after))
                local s_high = BG + (shadow_before - BG) * (1 - math.max(a_before, a_after))
                assert(mid_s >= s_low - 4 and mid_s <= s_high + 4 and mid_s < BG,
                    string.format('case 1 tag exit shadow wrong: got %d expected %.1f..%.1f (before=%d)\n%s',
                        mid_s, s_low, s_high, shadow_before, dump()))
                checked_mid = true
            end
        end
        async.sleep(.004)
    end
    assert(checked_mid, 'case 1 never observed mid-exit alpha:\n' .. dump())
    assert(prev == BG, string.format('case 1 shadow did not settle to %d: %s', BG, table.concat(seq, ' ')))
    assert(read_rgb(300, 190) == BG, 'case 1 content did not settle to background: ' .. read_rgb(300, 190))
    assert(not exiting_line(), 'case 1 exiting line remained:\n' .. dump())
    assert(not dump():find('FADE_START', 1, true), 'case 1 overlay remained:\n' .. dump())

    home:view_only()
    assert(async.wait_for_condition(function()
        return not dump():find('FADE_START', 1, true)
            and read_rgb(300, 190) == content_before
            and read_rgb(404, 190) == shadow_before
    end, 4, .02), 'case 1 switching back did not restore content and shadow:\n' .. dump())
    c1.animation = false
    c1:kill()
    assert(async.wait_for_no_clients(2))
    beautiful.shadow_enabled = false
    awesome.shadow_reload()
    os.remove(r1)

    -- Case 2: one of two tiled clients minimized with the same tag policy.
    local wa = s.workarea
    local stay, r_stay = spawn_client('TAG_MIN_STAY', {
        floating = false, border_width = 0, shadow = false, titlebars_enabled = false,
        animation = false,
    }, 'ff2040a0')
    local leave, r_leave = spawn_client('TAG_MIN_LEAVE', {
        floating = false, border_width = 0, shadow = false, titlebars_enabled = false,
        animation = {easing = 'linear', tag = {duration = duration, exit = 'fade', enter = 'fade'}},
    }, 'ffe04020')
    assert(async.wait_for_condition(function()
        local g = leave:geometry()
        if g.width <= 0 or g.height <= 0 then return false end
        local r, g_ch, b = read_rgb(g.x + math.floor(g.width / 2), g.y + math.floor(g.height / 2))
        return r == 0xe0 and g_ch == 0x40 and b == 0x20
    end, 2, .02), 'case 2 tiled leaving client did not paint')
    local lg = leave:geometry()
    local lx, ly = lg.x + math.floor(lg.width / 2), lg.y + math.floor(lg.height / 2)

    leave.minimized = true
    assert(async.wait_for_condition(function()
        return exiting_line() ~= nil
    end, 2, .01), 'case 2 minimize exit did not start:\n' .. dump())
    local sg = stay:geometry()
    assert(sg.width == wa.width and sg.height == wa.height,
        string.format('case 2 remaining client did not take full workarea on first frame: got %dx%d want %dx%d',
            sg.width, sg.height, wa.width, wa.height))
    assert(async.wait_for_condition(function()
        local a = exiting_alpha()
        return a and a > 0.2 and a < 0.75
    end, 2, .01), 'case 2 minimize exit alpha did not advance:\n' .. dump())
    local a2_before = exiting_alpha()
    local r2_mid = read_rgb(lx, ly)
    local a2_after = exiting_alpha() or a2_before
    local r2_low = 0x20 + (0xe0 - 0x20) * (1 - math.max(a2_before, a2_after))
    local r2_high = 0x20 + (0xe0 - 0x20) * (1 - math.min(a2_before, a2_after))
    assert(r2_mid >= r2_low - 6 and r2_mid <= r2_high + 6,
        string.format('case 2 minimize exit content pixel wrong: got %d expected %.1f..%.1f (alpha %.3f..%.3f)\n%s',
            r2_mid, r2_low, r2_high, a2_before, a2_after, dump()))
    assert(async.wait_for_condition(function()
        return not exiting_line()
    end, 4, .02), 'case 2 minimize exit did not finish:\n' .. dump())
    assert(not dump():find('FADE_START', 1, true), 'case 2 overlay remained:\n' .. dump())
    local sr, sg_ch, sb = read_rgb(lx, ly)
    assert(sr == 0x20 and sg_ch == 0x40 and sb == 0xa0,
        string.format('case 2 settled pixel wrong: got %d,%d,%d expected 32,64,160', sr, sg_ch, sb))
    leave.animation = false
    leave:kill()
    stay:kill()
    assert(async.wait_for_no_clients(2))
    os.remove(r_stay)
    os.remove(r_leave)

    -- Case 3: tag switch with tag = D (default grow exit): inside frame is content, left area is BG.
    local c3, r3 = spawn_client('TAG_EXIT_GROW', {
        floating = true, border_width = 0, shadow = false, titlebars_enabled = false,
        x = 200, y = 120, width = 200, height = 140,
        animation = {easing = 'linear', tag = duration},
    })
    assert(async.wait_for_condition(function()
        return read_rgb(300, 190) == CONTENT
    end, 2, .02), 'case 3 grow client did not paint')
    away:view_only()
    assert(async.wait_for_condition(function()
        local bx, by, bw, bh = exiting_box()
        return bx and bw < 150 and bw > 40 and bh < 110 and bh > 30
    end, 2, .01), 'case 3 grow exit did not shrink:\n' .. dump())
    local bx, by, bw, bh = exiting_box()
    local inside_x = bx + math.floor(bw / 2)
    local inside_y = by + math.floor(bh / 2)
    -- Original bottom-right corner (390, 250) is now outside the shrinking box.
    local left_x, left_y = 390, 250
    assert(left_x >= bx + bw or left_y >= by + bh,
        string.format('case 3 left point still inside box %d,%d %dx%d', bx, by, bw, bh))
    local inside_r = read_rgb(inside_x, inside_y)
    local left_r = read_rgb(left_x, left_y)
    assert(inside_r == CONTENT,
        string.format('case 3 inside shrinking frame wrong: got %d expected %d (box %d,%d %dx%d)\n%s',
            inside_r, CONTENT, bx, by, bw, bh, dump()))
    assert(left_r == BG,
        string.format('case 3 area left by shrinking frame not background: got %d expected %d (box %d,%d %dx%d)\n%s',
            left_r, BG, bx, by, bw, bh, dump()))
    assert(async.wait_for_condition(function()
        return not exiting_line()
    end, 4, .02), 'case 3 grow exit did not finish:\n' .. dump())
    assert(read_rgb(300, 190) == BG, 'case 3 did not clear to background: ' .. read_rgb(300, 190))
    c3.animation = false
    c3:kill()
    assert(async.wait_for_no_clients(2))
    os.remove(r3)

    -- Case 4: floating client over tiled client minimized under tag = {duration = D, exit = 'fade'}.
    local t4_stay, r4_stay = spawn_client('TAG_STACK_TILED_STAY', {
        floating = false, border_width = 0, shadow = false, titlebars_enabled = false,
        animation = false,
    }, 'ff2040a0')
    local t4_leave, r4_leave = spawn_client('TAG_STACK_TILED_LEAVE', {
        floating = false, border_width = 0, shadow = false, titlebars_enabled = false,
        animation = {easing = 'linear', tag = {duration = duration, exit = 'fade'}},
    }, 'ffe04020')
    assert(async.wait_for_condition(function()
        local g = t4_leave:geometry()
        if g.width <= 0 or g.height <= 0 then return false end
        local r, g_ch, b = read_rgb(g.x + math.floor(g.width / 2), g.y + math.floor(g.height / 2))
        return r == 0xe0 and g_ch == 0x40 and b == 0x20
    end, 2, .02), 'case 4 tiled leaving client did not paint')
    local tg4 = t4_leave:geometry()
    local f4, rf4 = spawn_client('TAG_STACK_FLOAT_OVER', {
        floating = true, border_width = 0, shadow = false, titlebars_enabled = false,
        x = tg4.x + 20, y = tg4.y + 20, width = 180, height = 140,
        animation = false,
    }, 'ff20c040')
    f4:raise()
    local ox4, oy4 = tg4.x + 100, tg4.y + 90
    local fx4, fy4 = tg4.x + 100, tg4.y + tg4.height - 60
    assert(async.wait_for_condition(function()
        local r, g_ch, b = read_rgb(ox4, oy4)
        local lr, lg_ch, lb = read_rgb(fx4, fy4)
        return r == 0x20 and g_ch == 0xc0 and b == 0x40
            and lr == 0xe0 and lg_ch == 0x40 and lb == 0x20
    end, 2, .02), 'case 4 floating over tiled did not paint')
    t4_leave.minimized = true
    local seen4, saw_fade4, polls4 = false, false, 0
    local deadline4 = GLib.get_monotonic_time() + 4e6
    while GLib.get_monotonic_time() < deadline4 do
        local r, g_ch, b = read_rgb(ox4, oy4)
        polls4 = polls4 + 1
        assert(r == 0x20 and g_ch == 0xc0 and b == 0x40,
            string.format('case 4 floating over minimized tiled overlap (%d,%d) changed on poll %d: got %d,%d,%d expected 32,192,64\n%s',
                ox4, oy4, polls4, r, g_ch, b, dump()))
        local line = exiting_line()
        if line then
            seen4 = true
            if not saw_fade4 then
                local a = exiting_alpha(line)
                if a and a > 0.2 and a < 0.75 then
                    local fr = read_rgb(fx4, fy4)
                    if fr > 0x20 + 10 and fr < 0xe0 - 10 then
                        saw_fade4 = true
                    end
                end
            end
        elseif seen4 then
            break
        end
        async.sleep(.01)
    end
    assert(seen4, 'case 4 minimize exit never started:\n' .. dump())
    assert(not exiting_line(), 'case 4 minimize exit did not finish:\n' .. dump())
    assert(saw_fade4, 'case 4 leaving tiled client did not fade outside overlap:\n' .. dump())
    t4_leave.animation = false
    t4_leave:kill()
    f4:kill()
    t4_stay:kill()
    assert(async.wait_for_no_clients(2))
    os.remove(r4_stay)
    os.remove(r4_leave)
    os.remove(rf4)

    away:delete()
    wall:remove_screen(s)
    runner.done()
end)
