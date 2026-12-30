-- timeout: 90
local runner = require('_runner')
local async = require('_async')
local awful = require('awful')
local beautiful = require('beautiful')
local ruled = require('ruled')
local animation = require('somewm.animation')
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

local function exiting_lines()
    local lines = {}
    for line in dump():gmatch('[^\n]+') do
        if line:match('^  %- ') then
            lines[#lines + 1] = line
        end
    end
    return lines
end

local function exiting_line()
    return exiting_lines()[1]
end

local function exiting_alpha(line)
    line = line or exiting_line()
    if not line then return nil end
    return tonumber(line:match('fade_alpha ([%d.]+)')) or 0
end

local function exiting_box(line)
    line = line or exiting_line()
    if not line then return nil end
    local bx, by, bw, bh = line:match('box (%-?%d+),(%-?%d+) (%d+)x(%d+)')
    if bx then return tonumber(bx), tonumber(by), tonumber(bw), tonumber(bh) end
end

local function assert_clean_after_exit(px, py, expected_clients, bg_r, bg_g, bg_b)
    bg_r = bg_r or BG
    bg_g = bg_g or bg_r
    bg_b = bg_b or bg_r
    assert(async.wait_for_condition(function()
        return not exiting_line()
    end, 4, .02), 'exiting line remained in dump:\n' .. dump())
    assert(not dump():find('FADE_START', 1, true), 'overlay remained in dump:\n' .. dump())
    assert(#client.get() == expected_clients,
        string.format('expected %d clients, got %d', expected_clients, #client.get()))
    if px and py then
        local r, g, b = read_rgb(px, py)
        assert(r == bg_r and g == bg_g and b == bg_b,
            string.format('settled pixel (%d,%d) = %d,%d,%d expected %d,%d,%d',
                px, py, r, g, b, bg_r, bg_g, bg_b))
    end
end

local function spawn_client(class, props, color_arg, extra_flag)
    ruled.client.append_rule {rule = {class = class}, properties = props}
    local report = os.tmpname()
    local cmd = {binary}
    if extra_flag then cmd[#cmd + 1] = extra_flag end
    cmd[#cmd + 1] = class
    cmd[#cmd + 1] = report
    cmd[#cmd + 1] = '0'
    cmd[#cmd + 1] = color_arg or 'ffe0e0e0'
    cmd[#cmd + 1] = '0'
    awful.spawn(cmd)
    local c = assert(async.wait_for_client(class, 2))
    return c, report
end

runner.run_async(function()
    local wall = awful.wallpaper {screen = s, bg = '#202020'}
    mouse.coords{x = 1200, y = 650}
    s.selected_tag.layout = awful.layout.suit.tile
    local duration = 1.6

    -- Case 1: floating client with disappear = {opacity = 0}, linear easing.
    local c1, r1 = spawn_client('CLOSE_FADE', {
        floating = true, border_width = 2, border_color = '#00ff00', shadow = false,
        titlebars_enabled = false, x = 200, y = 120, width = 200, height = 120,
        animation = {duration = duration, easing = 'linear', disappear = {opacity = 0}},
    })
    assert(async.wait_for_condition(function()
        return read_rgb(300, 180) == CONTENT
    end, 2, .02), 'floating client content did not paint')
    local t0 = GLib.get_monotonic_time()
    c1:kill()
    assert(async.wait_for_condition(function() return not c1.valid end, 2, .01), 'c1 did not unmanage')
    assert(async.wait_for_condition(function()
        local a = exiting_alpha()
        return a and a > 0.15
    end, 2, .01), 'c1 close exit did not start:\n' .. dump())
    async.sleep(.25)
    local a_before = exiting_alpha()
    local elapsed = (GLib.get_monotonic_time() - t0) / 1e6
    local cr, cg, cb = read_rgb(300, 180)
    local a_after = exiting_alpha()
    local expected_a = math.min(1, elapsed / duration)
    assert(a_before and a_after and math.abs(a_before - expected_a) < 0.25,
        string.format('case 1 alpha %.3f disagrees with elapsed %.3f (expected %.3f)',
            a_before or -1, elapsed, expected_a))
    local low = BG + (CONTENT - BG) * (1 - math.max(a_before, a_after))
    local high = BG + (CONTENT - BG) * (1 - math.min(a_before, a_after))
    assert(cr >= low - 6 and cr <= high + 6 and cg >= low - 6 and cg <= high + 6,
        string.format('case 1 content pixel faded wrong: got %d,%d,%d expected %.1f..%.1f (alpha %.3f..%.3f)\n%s',
            cr, cg, cb, low, high, a_before, a_after, dump()))
    assert_clean_after_exit(300, 180, 0)
    os.remove(r1)

    -- Case 2: disappear = {opacity = 0, offset = {y = 60}}.
    local c2, r2 = spawn_client('CLOSE_OFFSET', {
        floating = true, border_width = 0, shadow = false, titlebars_enabled = false,
        x = 200, y = 120, width = 200, height = 100,
        animation = {duration = duration, easing = 'linear',
            disappear = {opacity = 0, offset = {y = 60}}},
    })
    assert(async.wait_for_condition(function()
        return read_rgb(300, 170) == CONTENT
    end, 2, .02), 'offset client content did not paint')
    c2:kill()
    assert(async.wait_for_condition(function() return not c2.valid end, 2, .01), 'c2 did not unmanage')
    assert(async.wait_for_condition(function()
        local _, by = exiting_box()
        return by and by >= 140
    end, 2, .01), 'c2 offset exit did not move:\n' .. dump())
    local _, ey = exiting_box()
    local a2_before = exiting_alpha()
    local moved_y = ey + 90
    local settled_r = read_rgb(300, 125)
    local moved_r = read_rgb(300, moved_y)
    local a2_after = exiting_alpha()
    assert(settled_r == BG,
        string.format('case 2 old top area still drawn: got %d expected %d (ey=%d)', settled_r, BG, ey))
    local low2 = BG + (CONTENT - BG) * (1 - math.max(a2_before, a2_after))
    local high2 = BG + (CONTENT - BG) * (1 - math.min(a2_before, a2_after))
    assert(moved_r >= low2 - 6 and moved_r <= high2 + 6,
        string.format('case 2 moved content pixel wrong at y=%d: got %d expected %.1f..%.1f\n%s',
            moved_y, moved_r, low2, high2, dump()))
    assert_clean_after_exit(300, moved_y, 0)
    os.remove(r2)

    -- Case 3: client with a titlebar and shadow.
    beautiful.shadow_enabled = true
    beautiful.shadow_radius, beautiful.shadow_spread = 12, 0
    beautiful.shadow_offset_x, beautiful.shadow_offset_y = 0, 0
    beautiful.shadow_opacity, beautiful.shadow_color = 0.75, '#000000'
    awesome.shadow_reload()
    local c3, r3 = spawn_client('CLOSE_TITLEBAR', {
        floating = true, border_width = 0, shadow = true,
        x = 200, y = 120, width = 200, height = 140,
        animation = {duration = duration, easing = 'linear', disappear = {opacity = 0}},
    })
    awful.titlebar(c3, {size = 32, bg_normal = '#30c060', bg_focus = '#30c060'})
    assert(async.wait_for_condition(function()
        local tr, tg, tb = read_rgb(300, 136)
        return tr == 0x30 and tg == 0xc0 and tb == 0x60 and read_rgb(300, 200) == CONTENT
    end, 2, .02), 'titlebar or content did not paint')
    local shadow_before_r = read_rgb(404, 190)
    assert(shadow_before_r < BG,
        string.format('shadow did not paint before close: got %d expected < %d', shadow_before_r, BG))
    c3:kill()
    assert(async.wait_for_condition(function() return not c3.valid end, 2, .01), 'c3 did not unmanage')
    assert(async.wait_for_condition(function()
        local a = exiting_alpha()
        return a and a > 0.15
    end, 2, .01), 'c3 close exit did not start:\n' .. dump())
    async.sleep(.2)
    local a3_before = exiting_alpha()
    local _, tg = read_rgb(300, 136)
    local cr3 = read_rgb(300, 200)
    local sr3 = read_rgb(404, 190)
    local a3_after = exiting_alpha()
    local tb_low = BG + (0xc0 - BG) * (1 - math.max(a3_before, a3_after))
    local tb_high = BG + (0xc0 - BG) * (1 - math.min(a3_before, a3_after))
    assert(tg >= tb_low - 6 and tg <= tb_high + 6,
        string.format('case 3 titlebar green wrong: got %d expected %.1f..%.1f\n%s',
            tg, tb_low, tb_high, dump()))
    local c3_low = BG + (CONTENT - BG) * (1 - math.max(a3_before, a3_after))
    local c3_high = BG + (CONTENT - BG) * (1 - math.min(a3_before, a3_after))
    assert(cr3 >= c3_low - 6 and cr3 <= c3_high + 6,
        string.format('case 3 content wrong: got %d expected %.1f..%.1f\n%s',
            cr3, c3_low, c3_high, dump()))
    local sh_low = BG + (shadow_before_r - BG) * (1 - math.min(a3_before, a3_after))
    local sh_high = BG + (shadow_before_r - BG) * (1 - math.max(a3_before, a3_after))
    assert(sr3 >= sh_low - 4 and sr3 <= sh_high + 4 and sr3 < BG,
        string.format('case 3 shadow wrong: got %d expected %.1f..%.1f (before=%d)\n%s',
            sr3, sh_low, sh_high, shadow_before_r, dump()))
    -- Sample shadow every 4 ms until settled; it must increase monotonically to BG with no end flash.
    local seq, prev = {sr3}, sr3
    local quiet = 0
    while quiet < 150 do
        local v = read_rgb(404, 190)
        if v ~= prev then
            seq[#seq + 1] = v
            assert(v >= prev - 1,
                string.format('case 3 shadow darkened at exit end: %s\n%s', table.concat(seq, ' '), dump()))
            prev = v
            quiet = 0
        else
            quiet = quiet + 1
        end
        async.sleep(.004)
    end
    assert(prev == BG, string.format('case 3 shadow did not settle to %d: %s', BG, table.concat(seq, ' ')))
    assert_clean_after_exit(300, 200, 0)
    beautiful.shadow_enabled = false
    awesome.shadow_reload()
    os.remove(r3)

    -- Case 4: tiled client closes while a sibling remains and takes the full workarea.
    local wa = s.workarea
    local stay, r_stay = spawn_client('CLOSE_TILED_STAY', {
        floating = false, border_width = 0, shadow = false, titlebars_enabled = false,
        animation = false,
    }, 'ff2040a0')
    local leave, r_leave = spawn_client('CLOSE_TILED_LEAVE', {
        floating = false, border_width = 0, shadow = false, titlebars_enabled = false,
        animation = {duration = duration, easing = 'linear', disappear = {opacity = 0}},
    }, 'ffe04020')
    assert(async.wait_for_condition(function()
        local g = leave:geometry()
        if g.width <= 0 or g.height <= 0 then return false end
        local r, g_ch, b = read_rgb(g.x + math.floor(g.width / 2), g.y + math.floor(g.height / 2))
        return r == 0xe0 and g_ch == 0x40 and b == 0x20
    end, 2, .02), 'tiled leaving client did not paint')
    local lg = leave:geometry()
    local lx, ly = lg.x + math.floor(lg.width / 2), lg.y + math.floor(lg.height / 2)
    leave:kill()
    assert(async.wait_for_condition(function() return not leave.valid end, 2, .01), 'leave did not unmanage')
    assert(async.wait_for_condition(function()
        local sg = stay:geometry()
        local a = exiting_alpha()
        return sg.width == wa.width and sg.height == wa.height and a and a > 0.15
    end, 2, .01), 'sibling did not take workarea or exit did not start:\n' .. dump())
    async.sleep(.2)
    local a4_before = exiting_alpha()
    local tr4 = read_rgb(lx, ly)
    local a4_after = exiting_alpha()
    local r4_low = 0x20 + (0xe0 - 0x20) * (1 - math.max(a4_before, a4_after))
    local r4_high = 0x20 + (0xe0 - 0x20) * (1 - math.min(a4_before, a4_after))
    assert(tr4 >= r4_low - 6 and tr4 <= r4_high + 6,
        string.format('case 4 tiled exit pixel wrong: got %d expected %.1f..%.1f\n%s',
            tr4, r4_low, r4_high, dump()))
    assert_clean_after_exit(lx, ly, 1, 0x20, 0x40, 0xa0)
    stay:kill()
    assert(async.wait_for_no_clients(2))
    os.remove(r_stay)
    os.remove(r_leave)

    -- Case 5: subsurface + rounded corners kept during close exit.
    local c5, r5 = spawn_client('CLOSE_SUBSURFACE', {
        floating = true, border_width = 0, shadow = false, titlebars_enabled = false,
        shape = 24, x = 200, y = 120, width = 200, height = 200,
        animation = {duration = duration, easing = 'linear', disappear = {opacity = 0}},
    }, 'ff2040c0', '--subsurfaces')
    assert(async.wait_for_condition(function()
        local r, g, b = read_rgb(220, 140)
        return r == 0x20 and g == 0x40 and b == 0xc0
    end, 2, .02), 'subsurface parent did not paint')
    awesome.kill(c5.pid, 10) -- SIGUSR1 creates 100x100 white subsurface at (50, 50)
    assert(async.wait_for_condition(function()
        local r, g, b = read_rgb(300, 220)
        return r == 255 and g == 255 and b == 255
    end, 2, .02), 'subsurface did not paint')
    -- Outside rounded corner arc at (201, 121) stays background.
    assert(read_rgb(201, 121) == BG, 'rounded corner not clipped before close')
    c5:kill()
    assert(async.wait_for_condition(function() return not c5.valid end, 2, .01), 'c5 did not unmanage')
    assert(async.wait_for_condition(function()
        local a = exiting_alpha()
        return a and a > 0.15
    end, 2, .01), 'c5 close exit did not start:\n' .. dump())
    async.sleep(.2)
    local a5_before = exiting_alpha()
    local sub_r = read_rgb(300, 220)
    local _, _, par_b = read_rgb(225, 145)
    local corner_r = read_rgb(201, 121)
    local a5_after = exiting_alpha()
    local sub_low = BG + (255 - BG) * (1 - math.max(a5_before, a5_after))
    local sub_high = BG + (255 - BG) * (1 - math.min(a5_before, a5_after))
    assert(sub_r >= sub_low - 6 and sub_r <= sub_high + 6,
        string.format('case 5 subsurface pixel wrong: got %d expected %.1f..%.1f\n%s',
            sub_r, sub_low, sub_high, dump()))
    local par_low = BG + (0xc0 - BG) * (1 - math.max(a5_before, a5_after))
    local par_high = BG + (0xc0 - BG) * (1 - math.min(a5_before, a5_after))
    assert(par_b >= par_low - 6 and par_b <= par_high + 6,
        string.format('case 5 toplevel pixel wrong: got %d expected %.1f..%.1f\n%s',
            par_b, par_low, par_high, dump()))
    assert(corner_r == BG, 'case 5 rounded corner leaked outside arc: ' .. corner_r)
    assert_clean_after_exit(300, 220, 0)
    os.remove(r5)
    os.remove(r5 .. '.subsurface')

    -- Case 6: motion off (somewm.animation.enabled = false) keeps nothing and closes at once.
    animation.enabled = false
    local c6, r6 = spawn_client('CLOSE_MOTION_OFF', {
        floating = true, border_width = 0, shadow = false, titlebars_enabled = false,
        x = 200, y = 120, width = 200, height = 100,
        animation = {duration = duration, easing = 'linear', disappear = {opacity = 0}},
    })
    assert(async.wait_for_condition(function()
        return read_rgb(300, 170) == CONTENT
    end, 2, .02), 'motion-off client did not paint')
    c6:kill()
    assert(async.wait_for_condition(function() return not c6.valid end, 2, .01), 'c6 did not unmanage')
    async.sleep(.05)
    assert(not exiting_line(), 'motion-off close left an exiting element:\n' .. dump())
    assert(read_rgb(300, 170) == BG, 'motion-off close did not clear immediately: ' .. read_rgb(300, 170))
    assert(#client.get() == 0, 'c6 survived unmanage')
    animation.enabled = true
    os.remove(r6)

    -- Case 7: two clients closing in the same call.
    local c7a, r7a = spawn_client('CLOSE_BOTH_A', {
        floating = true, border_width = 0, shadow = false, titlebars_enabled = false,
        x = 100, y = 120, width = 160, height = 100,
        animation = {duration = duration, easing = 'linear', disappear = {opacity = 0}},
    }, 'ffe03030')
    local c7b, r7b = spawn_client('CLOSE_BOTH_B', {
        floating = true, border_width = 0, shadow = false, titlebars_enabled = false,
        x = 340, y = 120, width = 160, height = 100,
        animation = {duration = duration, easing = 'linear', disappear = {opacity = 0}},
    }, 'ff30e030')
    assert(async.wait_for_condition(function()
        local ra = read_rgb(180, 170)
        local _, gb = read_rgb(420, 170)
        return ra == 0xe0 and gb == 0xe0
    end, 2, .02), 'pair clients did not paint')
    c7a:kill()
    c7b:kill()
    assert(async.wait_for_no_clients(2))
    assert(async.wait_for_condition(function()
        local lines = exiting_lines()
        if #lines < 2 then return false end
        local a1, a2 = exiting_alpha(lines[1]), exiting_alpha(lines[2])
        return a1 and a2 and a1 > 0.15 and a2 > 0.15
    end, 2, .01), 'both clients did not exit together:\n' .. dump())
    local ra_mid = read_rgb(180, 170)
    local _, gb_mid = read_rgb(420, 170)
    assert(ra_mid > BG + 10 and ra_mid < 0xe0 - 10,
        string.format('case 7 client A not fading: got %d', ra_mid))
    assert(gb_mid > BG + 10 and gb_mid < 0xe0 - 10,
        string.format('case 7 client B not fading: got %d', gb_mid))
    assert_clean_after_exit(180, 170, 0)
    assert(read_rgb(420, 170) == BG, 'case 7 client B did not clear')
    os.remove(r7a)
    os.remove(r7b)

    -- Case 8: client closes while its tag is not viewed.
    local home = s.selected_tag
    local away = awful.tag.add('close-away', {screen = s, layout = awful.layout.suit.tile})
    local c8, r8 = spawn_client('CLOSE_HIDDEN_TAG', {
        floating = true, border_width = 0, shadow = false, titlebars_enabled = false,
        x = 200, y = 120, width = 200, height = 100,
        animation = {duration = duration, easing = 'linear',
            tag = 'none', disappear = {opacity = 0}},
    })
    assert(async.wait_for_condition(function()
        return read_rgb(300, 170) == CONTENT
    end, 2, .02), 'hidden-tag client did not paint')
    away:view_only()
    assert(async.wait_for_condition(function()
        return read_rgb(300, 170) == BG and not exiting_line()
    end, 2, .02), 'tag switch did not hide client')
    c8:kill()
    assert(async.wait_for_condition(function() return not c8.valid end, 2, .01), 'c8 did not unmanage')
    async.sleep(.05)
    assert(not exiting_line(), 'unviewed tag close created an exit:\n' .. dump())
    home:view_only()
    async.sleep(.05)
    assert(not exiting_line(), 'returning to tag showed a ghost exit:\n' .. dump())
    assert(read_rgb(300, 170) == BG, 'returning to tag showed stale pixels: ' .. read_rgb(300, 170))
    assert(#client.get() == 0, 'c8 survived unmanage')
    away:delete()
    os.remove(r8)

    -- Case 9: client closes during its own entrance.
    local c9, r9 = spawn_client('CLOSE_DURING_ENTER', {
        floating = true, border_width = 0, shadow = false, titlebars_enabled = false,
        x = 200, y = 120, width = 200, height = 100,
        animation = {duration = duration, easing = 'linear',
            appear = {opacity = 0}, disappear = {opacity = 0}},
    })
    -- Wait until partway into the entrance so opacity is clearly intermediate.
    assert(async.wait_for_condition(function()
        local r = read_rgb(300, 170)
        return r > BG + 40 and r < CONTENT - 30
    end, 2, .01), 'entrance did not reach intermediate alpha')
    local enter_r = read_rgb(300, 170)
    c9:kill()
    assert(async.wait_for_condition(function() return not c9.valid end, 2, .01), 'c9 did not unmanage')
    assert(async.wait_for_condition(function()
        return exiting_line() ~= nil
    end, 2, .01), 'mid-entrance close did not start exit:\n' .. dump())
    async.sleep(.25)
    local exit_r = read_rgb(300, 170)
    assert(exit_r > BG + 5 and exit_r < enter_r + 10,
        string.format('case 9 mid-entrance close pixel wrong: exit=%d enter=%d\n%s',
            exit_r, enter_r, dump()))
    assert_clean_after_exit(300, 170, 0)
    os.remove(r9)

    -- Case 10: close with disappear = 'none' keeps nothing and closes at once.
    local c10, r10 = spawn_client('CLOSE_NONE', {
        floating = true, border_width = 0, shadow = false, titlebars_enabled = false,
        x = 200, y = 120, width = 200, height = 100,
        animation = {duration = duration, easing = 'linear', disappear = 'none'},
    })
    assert(async.wait_for_condition(function()
        return read_rgb(300, 170) == CONTENT
    end, 2, .02), 'disappear=none client did not paint')
    c10:kill()
    assert(async.wait_for_condition(function() return not c10.valid end, 2, .01), 'c10 did not unmanage')
    async.sleep(.05)
    assert(not exiting_line(), 'disappear=none close left an exiting element:\n' .. dump())
    assert(read_rgb(300, 170) == BG, 'disappear=none did not clear immediately: ' .. read_rgb(300, 170))
    assert(#client.get() == 0, 'c10 survived unmanage')
    os.remove(r10)

    -- Case 11: interrupting a close exit with animation.enabled = false clears at once.
    local c11, r11 = spawn_client('CLOSE_INTERRUPT', {
        floating = true, border_width = 0, shadow = false, titlebars_enabled = false,
        x = 200, y = 120, width = 200, height = 100,
        animation = {duration = 3, easing = 'linear', disappear = {opacity = 0}},
    })
    assert(async.wait_for_condition(function()
        return read_rgb(300, 170) == CONTENT
    end, 2, .02), 'interrupt client did not paint')
    c11:kill()
    assert(async.wait_for_condition(function()
        local a = exiting_alpha()
        return not c11.valid and a and a > 0.05
    end, 2, .01), 'interrupt close exit did not start:\n' .. dump())
    assert(read_rgb(300, 170) > BG + 10, 'interrupt close did not draw content before snap')
    animation.enabled = false
    assert(async.wait_for_condition(function()
        return not exiting_line() and read_rgb(300, 170) == BG
    end, 1, .02), 'interrupted close exit did not clear immediately:\n' .. dump())
    assert(not dump():find('FADE_START', 1, true), 'interrupted close kept overlay')
    animation.enabled = true
    os.remove(r11)

    -- Helper: poll an overlap pixel from the close until the exit ends; it must stay exact on every poll.
    local function assert_overlap_holds_during_exit(px, py, want_r, want_g, want_b, fade_px, fade_py, label)
        local seen_exit = false
        local saw_fade = false
        local polls = 0
        local deadline = GLib.get_monotonic_time() + 4e6
        while GLib.get_monotonic_time() < deadline do
            local r, g, b = read_rgb(px, py)
            polls = polls + 1
            assert(r == want_r and g == want_g and b == want_b,
                string.format('%s overlap pixel (%d,%d) changed on poll %d: got %d,%d,%d expected %d,%d,%d\n%s',
                    label, px, py, polls, r, g, b, want_r, want_g, want_b, dump()))
            local line = exiting_line()
            if line then
                seen_exit = true
                if fade_px and not saw_fade then
                    local a = exiting_alpha(line)
                    if a and a > 0.2 and a < 0.75 then
                        local fr = read_rgb(fade_px, fade_py)
                        if fr > BG + 10 and fr < 0xe0 - 10 then
                            saw_fade = true
                        end
                    end
                end
            elseif seen_exit then
                break
            end
            async.sleep(.01)
        end
        assert(seen_exit, label .. ' exit never started:\n' .. dump())
        assert(not exiting_line(), label .. ' exit did not finish:\n' .. dump())
        if fade_px then
            assert(saw_fade, label .. ' leaving client did not fade outside overlap:\n' .. dump())
        end
    end

    -- Case 12: tiled client closes beneath an overlapping floating client (and beside a tiled sibling).
    local t12_stay, r12_stay = spawn_client('CLOSE_STACK_TILED_STAY', {
        floating = false, border_width = 0, shadow = false, titlebars_enabled = false,
        animation = false,
    }, 'ff2040a0')
    local t12_leave, r12_leave = spawn_client('CLOSE_STACK_TILED_LEAVE', {
        floating = false, border_width = 0, shadow = false, titlebars_enabled = false,
        animation = {duration = duration, easing = 'linear', disappear = {opacity = 0}},
    }, 'ffe04020')
    assert(async.wait_for_condition(function()
        local g = t12_leave:geometry()
        if g.width <= 0 or g.height <= 0 then return false end
        local r, g_ch, b = read_rgb(g.x + math.floor(g.width / 2), g.y + math.floor(g.height / 2))
        return r == 0xe0 and g_ch == 0x40 and b == 0x20
    end, 2, .02), 'case 12 tiled leaving client did not paint')
    local tg12 = t12_leave:geometry()
    local f12, rf12 = spawn_client('CLOSE_STACK_FLOAT_OVER_TILED', {
        floating = true, border_width = 0, shadow = false, titlebars_enabled = false,
        x = tg12.x + 20, y = tg12.y + 20, width = 180, height = 140,
        animation = false,
    }, 'ff20c040')
    f12:raise()
    local ox12, oy12 = tg12.x + 100, tg12.y + 90
    local fx12, fy12 = tg12.x + 100, tg12.y + tg12.height - 60
    assert(async.wait_for_condition(function()
        local r, g_ch, b = read_rgb(ox12, oy12)
        local lr, lg_ch, lb = read_rgb(fx12, fy12)
        return r == 0x20 and g_ch == 0xc0 and b == 0x40
            and lr == 0xe0 and lg_ch == 0x40 and lb == 0x20
    end, 2, .02), 'case 12 floating over tiled did not paint')
    t12_leave:kill()
    assert_overlap_holds_during_exit(ox12, oy12, 0x20, 0xc0, 0x40, fx12, fy12,
        'case 12 floating over closing tiled')
    f12:kill()
    t12_stay:kill()
    assert(async.wait_for_no_clients(2))
    os.remove(r12_stay)
    os.remove(r12_leave)
    os.remove(rf12)

    -- Case 13: two overlapping floating clients; the lower one closes.
    local fl13_low, r13_low = spawn_client('CLOSE_FLOAT_LOW', {
        floating = true, border_width = 0, shadow = false, titlebars_enabled = false,
        x = 160, y = 120, width = 220, height = 160,
        animation = {duration = duration, easing = 'linear', disappear = {opacity = 0}},
    }, 'ffe04020')
    local fl13_hi, r13_hi = spawn_client('CLOSE_FLOAT_HIGH', {
        floating = true, border_width = 0, shadow = false, titlebars_enabled = false,
        x = 240, y = 160, width = 220, height = 160,
        animation = false,
    }, 'ff20c040')
    fl13_hi:raise()
    assert(async.wait_for_condition(function()
        local hr, hg, hb = read_rgb(300, 220)
        local lr, lg, lb = read_rgb(190, 150)
        return hr == 0x20 and hg == 0xc0 and hb == 0x40
            and lr == 0xe0 and lg == 0x40 and lb == 0x20
    end, 2, .02), 'case 13 overlapping floats did not paint')
    fl13_low:kill()
    assert_overlap_holds_during_exit(300, 220, 0x20, 0xc0, 0x40, 190, 150,
        'case 13 lower closing float under upper float')
    fl13_hi:kill()
    assert(async.wait_for_no_clients(2))
    os.remove(r13_low)
    os.remove(r13_hi)

    -- Case 14: two overlapping floating clients; the upper one closes.
    local fl14_low, r14_low = spawn_client('CLOSE_FLOAT_UNDER', {
        floating = true, border_width = 0, shadow = false, titlebars_enabled = false,
        x = 160, y = 120, width = 220, height = 160,
        animation = false,
    }, 'ff2040a0')
    local fl14_hi, r14_hi = spawn_client('CLOSE_FLOAT_OVER', {
        floating = true, border_width = 0, shadow = false, titlebars_enabled = false,
        x = 240, y = 160, width = 220, height = 160,
        animation = {duration = duration, easing = 'linear', disappear = {opacity = 0}},
    }, 'ffe04020')
    fl14_hi:raise()
    assert(async.wait_for_condition(function()
        local hr, hg, hb = read_rgb(300, 220)
        local lr, lg, lb = read_rgb(190, 150)
        return hr == 0xe0 and hg == 0x40 and hb == 0x20
            and lr == 0x20 and lg == 0x40 and lb == 0xa0
    end, 2, .02), 'case 14 overlapping floats did not paint')
    local t14 = GLib.get_monotonic_time()
    fl14_hi:kill()
    assert(async.wait_for_condition(function()
        local a = exiting_alpha()
        return not fl14_hi.valid and a and a > 0.25 and a < 0.75
    end, 2, .01), 'case 14 upper float exit did not advance:\n' .. dump())
    local a14_before = exiting_alpha()
    local elapsed14 = (GLib.get_monotonic_time() - t14) / 1e6
    local r14, _, b14 = read_rgb(300, 220)
    local a14_after = exiting_alpha() or a14_before
    local exp14 = math.min(1, elapsed14 / duration)
    assert(math.abs(a14_before - exp14) < 0.25,
        string.format('case 14 alpha %.3f disagrees with elapsed %.3f (expected %.3f)',
            a14_before, elapsed14, exp14))
    local r14_low = 0x20 + (0xe0 - 0x20) * (1 - math.max(a14_before, a14_after))
    local r14_high = 0x20 + (0xe0 - 0x20) * (1 - math.min(a14_before, a14_after))
    local b14_low = 0xa0 + (0x20 - 0xa0) * (1 - math.min(a14_before, a14_after))
    local b14_high = 0xa0 + (0x20 - 0xa0) * (1 - math.max(a14_before, a14_after))
    assert(r14 >= r14_low - 6 and r14 <= r14_high + 6 and b14 >= b14_low - 6 and b14 <= b14_high + 6,
        string.format('case 14 upper closing float overlap wrong: got r=%d b=%d expected r=%.1f..%.1f b=%.1f..%.1f\n%s',
            r14, b14, r14_low, r14_high, b14_low, b14_high, dump()))
    assert_clean_after_exit(300, 220, 1, 0x20, 0x40, 0xa0)
    fl14_low:kill()
    assert(async.wait_for_no_clients(2))
    os.remove(r14_low)
    os.remove(r14_hi)

    -- Case 15: ontop over closing normal client, and closing ontop client over normal client.
    local norm15, rn15 = spawn_client('CLOSE_NORMAL_UNDER_ONTOP', {
        floating = true, border_width = 0, shadow = false, titlebars_enabled = false,
        x = 160, y = 120, width = 220, height = 160,
        animation = {duration = duration, easing = 'linear', disappear = {opacity = 0}},
    }, 'ffe04020')
    local top15, rt15 = spawn_client('CLOSE_ONTOP_OVER_NORMAL', {
        floating = true, ontop = true, border_width = 0, shadow = false, titlebars_enabled = false,
        x = 240, y = 160, width = 220, height = 160,
        animation = false,
    }, 'ff20c040')
    assert(async.wait_for_condition(function()
        local hr, hg, hb = read_rgb(300, 220)
        local lr, lg, lb = read_rgb(190, 150)
        return hr == 0x20 and hg == 0xc0 and hb == 0x40
            and lr == 0xe0 and lg == 0x40 and lb == 0x20
    end, 2, .02), 'case 15a ontop over normal did not paint')
    norm15:kill()
    assert_overlap_holds_during_exit(300, 220, 0x20, 0xc0, 0x40, 190, 150,
        'case 15a ontop over closing normal')
    top15:kill()
    assert(async.wait_for_no_clients(2))
    os.remove(rn15)
    os.remove(rt15)

    local norm15b, rn15b = spawn_client('CLOSE_NORMAL_STAY_B', {
        floating = true, border_width = 0, shadow = false, titlebars_enabled = false,
        x = 160, y = 120, width = 220, height = 160,
        animation = false,
    }, 'ff2040a0')
    local top15b, rt15b = spawn_client('CLOSE_ONTOP_LEAVE_B', {
        floating = true, ontop = true, border_width = 0, shadow = false, titlebars_enabled = false,
        x = 240, y = 160, width = 220, height = 160,
        animation = {duration = duration, easing = 'linear', disappear = {opacity = 0}},
    }, 'ffe04020')
    assert(async.wait_for_condition(function()
        local hr, hg, hb = read_rgb(300, 220)
        local lr, lg, lb = read_rgb(190, 150)
        return hr == 0xe0 and hg == 0x40 and hb == 0x20
            and lr == 0x20 and lg == 0x40 and lb == 0xa0
    end, 2, .02), 'case 15b closing ontop over normal did not paint')
    local t15b = GLib.get_monotonic_time()
    top15b:kill()
    assert(async.wait_for_condition(function()
        local a = exiting_alpha()
        return not top15b.valid and a and a > 0.25 and a < 0.75
    end, 2, .01), 'case 15b ontop exit did not advance:\n' .. dump())
    local a15_before = exiting_alpha()
    local elapsed15 = (GLib.get_monotonic_time() - t15b) / 1e6
    local r15, _, b15 = read_rgb(300, 220)
    local a15_after = exiting_alpha() or a15_before
    local exp15 = math.min(1, elapsed15 / duration)
    assert(math.abs(a15_before - exp15) < 0.25,
        string.format('case 15b alpha %.3f disagrees with elapsed %.3f (expected %.3f)',
            a15_before, elapsed15, exp15))
    local r15_low = 0x20 + (0xe0 - 0x20) * (1 - math.max(a15_before, a15_after))
    local r15_high = 0x20 + (0xe0 - 0x20) * (1 - math.min(a15_before, a15_after))
    local b15_low = 0xa0 + (0x20 - 0xa0) * (1 - math.min(a15_before, a15_after))
    local b15_high = 0xa0 + (0x20 - 0xa0) * (1 - math.max(a15_before, a15_after))
    assert(r15 >= r15_low - 6 and r15 <= r15_high + 6 and b15 >= b15_low - 6 and b15 <= b15_high + 6,
        string.format('case 15b closing ontop overlap wrong: got r=%d b=%d expected r=%.1f..%.1f b=%.1f..%.1f\n%s',
            r15, b15, r15_low, r15_high, b15_low, b15_high, dump()))
    assert_clean_after_exit(300, 220, 1, 0x20, 0x40, 0xa0)
    norm15b:kill()
    assert(async.wait_for_no_clients(2))
    os.remove(rn15b)
    os.remove(rt15b)

    -- Case 16: compositor quits while a close exit is active (must release cleanly).
    local c12, r12 = spawn_client('CLOSE_ON_QUIT', {
        floating = true, border_width = 0, shadow = false, titlebars_enabled = false,
        x = 200, y = 120, width = 200, height = 100,
        animation = {duration = 4, easing = 'linear', disappear = {opacity = 0}},
    })
    assert(async.wait_for_condition(function()
        return read_rgb(300, 170) == CONTENT
    end, 2, .02), 'quit client did not paint')
    c12:kill()
    assert(async.wait_for_condition(function()
        local a = exiting_alpha()
        return not c12.valid and a and a > 0.05
    end, 2, .01), 'quit close exit did not start:\n' .. dump())
    local q_r = read_rgb(300, 170)
    assert(q_r > BG + 10, string.format('quit close exit did not draw content: got %d (alpha=%s)\n%s',
        q_r, tostring(exiting_alpha()), dump()))
    os.remove(r12)

    wall:remove_screen(s)
    runner.done()
end)
