-- Regression guard for tag switches with layout animation enabled (no tag duration),
-- target-size configuring during size animations, and configure_retry timing.
-- timeout: 45
local runner = require('_runner')
local async = require('_async')
local awful = require('awful')
local beautiful = require('beautiful')
local animation = require('somewm.animation')
local utils = require('_utils')
local binary = assert(utils.binary_or_skip('./build-test/test-transient-client'))
local s = screen[1]

local function dump()
    return awesome._clay_tree(s)
end

local function client_box(class)
    for line in dump():gmatch('[^\n]+') do
        if line:find('CLIENT ' .. class .. ' ', 1, true) then
            local x, y, w, h = line:match('box (%-?%d+),(%-?%d+) (%d+)x(%d+)')
            if x then return {tonumber(x), tonumber(y), tonumber(w), tonumber(h)} end
        end
    end
end

local function read_history(path)
    local f = io.open(path)
    if not f then return {} end
    local out = {}
    for line in f:lines() do
        local w, h = line:match('^(%-?%d+) (%-?%d+)$')
        if w then out[#out + 1] = {tonumber(w), tonumber(h)} end
    end
    f:close()
    return out
end

runner.run_async(function()
    local t1 = s.tags[1]
    local t2 = s.tags[2] or awful.tag.add('two', {screen = s, layout = awful.layout.suit.tile})
    t1.layout = awful.layout.suit.tile
    t1.master_width_factor = 0.5
    t1.gap = 0
    t1:view_only()

    -- Part 1: beautiful.animation_layout_duration = 0.2, animation_tag_duration unset.
    -- Switching away and back must NOT enter 0x0, grow, or configure the client at min size.
    beautiful.animation_layout_duration = 0.2
    beautiful.animation_tag_duration = nil
    beautiful.animation_tag = nil

    local report = os.tmpname()
    local bounds = os.tmpname()
    local history = os.tmpname()
    awful.spawn {binary, 'TAG_SNAP_MIN', report, '460', 'ff204060', '260', '0', '0', '0', '0', bounds, history}
    assert(async.wait_for_condition(function() return utils.find_client_by_class('TAG_SNAP_MIN') end, 3, 0.02))
    local c = utils.find_client_by_class('TAG_SNAP_MIN')
    c.floating, c.shadow, c.border_width = false, false, 0
    assert(async.wait_for_condition(function()
        local b = client_box('TAG_SNAP_MIN')
        return b and b[3] == s.workarea.width and b[4] == s.workarea.height
    end, 3, 0.02), 'initial tiled layout did not settle')
    async.sleep(0.1)

    local before_count = #read_history(history)
    local saw_zero_or_small = false
    local function on_solved()
        local b = client_box('TAG_SNAP_MIN')
        if b and (b[3] < s.workarea.width or b[4] < s.workarea.height) then
            saw_zero_or_small = true
        end
    end

    t2:view_only()
    async.sleep(0.15)
    s:connect_signal('clay::solved', on_solved)
    t1:view_only()
    async.sleep(0.35)
    s:disconnect_signal('clay::solved', on_solved)

    assert(not saw_zero_or_small, 'tag switch with unset animation_tag_duration animated through a small/0x0 frame')
    local after_tag = read_history(history)
    for i = before_count + 1, #after_tag do
        local cfg = after_tag[i]
        assert(cfg[1] == s.workarea.width and cfg[2] == s.workarea.height,
            string.format('tag switch sent unexpected configure %dx%d (want %dx%d)',
                cfg[1], cfg[2], s.workarea.width, s.workarea.height))
    end

    -- Part 2: Intentional size animation (layout resize) must animate the frame visually
    -- while configuring the client ONLY with the final target size (no intermediate sizes).
    beautiful.animation_layout_duration = 0.6
    local report2 = os.tmpname()
    awful.spawn {binary, 'TAG_SNAP_PEER', report2, '0', 'ff406020', '0'}
    assert(async.wait_for_condition(function() return utils.find_client_by_class('TAG_SNAP_PEER') end, 3, 0.02))
    local peer = utils.find_client_by_class('TAG_SNAP_PEER')
    peer.floating, peer.shadow, peer.border_width = false, false, 0
    async.sleep(0.8)

    local before_resize = #read_history(history)
    local saw_intermediate_frame = false
    local client_anim_starts, client_anim_ends = 0, 0
    c:connect_signal('animation::start', function() client_anim_starts = client_anim_starts + 1 end)
    c:connect_signal('animation::end', function() client_anim_ends = client_anim_ends + 1 end)
    local half_w = math.floor(s.workarea.width * 0.5)
    local wide_w = math.floor(s.workarea.width * 0.7)
    local narrow_w = s.workarea.width - wide_w
    local function on_resize_solved()
        local b = client_box('TAG_SNAP_MIN')
        if b and b[3] ~= half_w and b[3] ~= wide_w and b[3] ~= narrow_w then
            saw_intermediate_frame = true
        end
    end
    s:connect_signal('clay::solved', on_resize_solved)
    t1.master_width_factor = 0.3
    async.sleep(0.8)
    s:disconnect_signal('clay::solved', on_resize_solved)

    assert(saw_intermediate_frame, 'layout resize did not animate visually')
    assert(client_anim_starts == 1 and client_anim_ends == 1,
        string.format('client signals after one layout resize: starts=%d ends=%d, want 1 and 1',
            client_anim_starts, client_anim_ends))
    local final_box = client_box('TAG_SNAP_MIN')
    local want_w = math.max(final_box[3], 460)
    local want_h = math.max(final_box[4], 260)
    local after_resize = read_history(history)
    assert(#after_resize > before_resize, 'client received no configure for layout resize')
    for i = before_resize + 1, #after_resize do
        local cfg = after_resize[i]
        assert(cfg[1] == want_w and cfg[2] == want_h,
            string.format('size animation sent intermediate configure %dx%d (final target %dx%d)',
                cfg[1], cfg[2], want_w, want_h))
    end

    -- Part 2b: a shrinking client keeps its size until the animation ends, so
    -- its frame is never wider than the surface it draws.
    local before_shrink = #read_history(history)
    local start_w = client_box('TAG_SNAP_MIN')[3]
    local saw_shrinking_frame, early_configure = false, false
    local function on_shrink_solved()
        local b = client_box('TAG_SNAP_MIN')
        if b and b[3] < start_w and b[3] > half_w then
            saw_shrinking_frame = true
            if #read_history(history) > before_shrink then early_configure = true end
        end
    end
    s:connect_signal('clay::solved', on_shrink_solved)
    t1.master_width_factor = 0.5
    async.sleep(0.8)
    s:disconnect_signal('clay::solved', on_shrink_solved)

    assert(saw_shrinking_frame, 'layout shrink did not animate visually')
    assert(not early_configure, 'shrinking client was configured before its animation ended')
    local shrunk_box = client_box('TAG_SNAP_MIN')
    local shrunk_w = math.max(shrunk_box[3], 460)
    local shrunk_h = math.max(shrunk_box[4], 260)
    local after_shrink = read_history(history)
    assert(#after_shrink > before_shrink, 'client received no configure after the shrink')
    for i = before_shrink + 1, #after_shrink do
        local cfg = after_shrink[i]
        assert(cfg[1] == shrunk_w and cfg[2] == shrunk_h,
            string.format('shrink sent configure %dx%d (final target %dx%d)',
                cfg[1], cfg[2], shrunk_w, shrunk_h))
    end

    -- Part 2d: at a width that is not a whole pixel the client gets one size
    -- per change, growing or shrinking, and it is the size its surface box
    -- settles on. The frame settles on a rounded box.
    local function surface_size()
        for line in dump():gmatch('[^\n]+') do
            if line:find('SURFACE TAG_SNAP_MIN ', 1, true) then
                local w, h = line:match('box %-?%d+,%-?%d+ (%d+)x(%d+)')
                if w then return tonumber(w), tonumber(h) end
            end
        end
    end
    for _, factor in ipairs {0.613, 0.437, 0.5} do
        local before_fraction = #read_history(history)
        t1.master_width_factor = factor
        async.sleep(0.9)
        local sw, sh = surface_size()
        local after_fraction = read_history(history)
        assert(sw and #after_fraction > before_fraction,
            string.format('no configure for master_width_factor %.3f', factor))
        for i = before_fraction + 1, #after_fraction do
            local cfg = after_fraction[i]
            assert(cfg[1] == sw and cfg[2] == sh, string.format(
                'master_width_factor %.3f sent configure %dx%d for a %dx%d surface box',
                factor, cfg[1], cfg[2], sw, sh))
        end
    end

    -- Part 2c: with motion off a layout resize and a tag switch snap. The
    -- client still emits one animation::start then one animation::end for
    -- each, no frame shows a size in between, and it gets only its final size.
    beautiful.animation_tag_duration = 0.6
    animation.reduced_motion = true
    async.sleep(0.1)
    local snap_events = ''
    c:connect_signal('animation::start', function() snap_events = snap_events .. 's' end)
    c:connect_signal('animation::end', function() snap_events = snap_events .. 'e' end)
    local before_snap = #read_history(history)
    local saw_snap_between = false
    local function on_snap_solved()
        local b = client_box('TAG_SNAP_MIN')
        if b and ((b[3] ~= half_w and b[3] ~= wide_w and b[3] ~= narrow_w) or b[4] ~= s.workarea.height) then
            saw_snap_between = true
        end
    end
    s:connect_signal('clay::solved', on_snap_solved)
    for _, step in ipairs {
        {'layout resize', function() t1.master_width_factor = 0.7 end},
        {'tag exit', function() t2:view_only() end},
        {'tag enter', function() t1:view_only() end},
    } do
        snap_events = ''
        step[2]()
        assert(async.wait_for_condition(function() return snap_events == 'se' end, 0.5, 0.02),
            string.format('%s with motion off did not emit start then end: "%s"', step[1], snap_events))
        async.sleep(0.2)
        assert(snap_events == 'se',
            string.format('%s with motion off emitted extra signals: "%s"', step[1], snap_events))
    end
    s:disconnect_signal('clay::solved', on_snap_solved)
    assert(not saw_snap_between, 'a client frame took a size in between with motion off')
    local snapped_box = client_box('TAG_SNAP_MIN')
    local snapped_w = math.max(snapped_box[3], 460)
    local snapped_h = math.max(snapped_box[4], 260)
    local after_snap = read_history(history)
    for i = before_snap + 1, #after_snap do
        local cfg = after_snap[i]
        assert(cfg[1] == snapped_w and cfg[2] == snapped_h,
            string.format('motion off sent configure %dx%d (final %dx%d)',
                cfg[1], cfg[2], snapped_w, snapped_h))
    end
    animation.reduced_motion = nil
    beautiful.animation_tag_duration = nil

    -- Part 3: configure_retry must wait ~250ms before retry #1 (not 1 ms) and still recover a stale client.
    beautiful.animation_layout_duration = 0
    peer:kill()
    c:kill()
    assert(async.wait_for_condition(function() return not c.valid and not peer.valid end, 3, 0.02))

    local report3 = os.tmpname()
    local bounds3 = os.tmpname()
    local history3 = os.tmpname()
    -- stale = 2: first 2 new-size configures are acknowledged with the old buffer size.
    awful.spawn {binary, 'RETRY_CLIENT', report3, '0', 'ff602040', '0', '0', '0', '0', '2', bounds3, history3}
    assert(async.wait_for_condition(function() return utils.find_client_by_class('RETRY_CLIENT') end, 3, 0.02))
    local rc = utils.find_client_by_class('RETRY_CLIENT')
    rc.floating, rc.shadow, rc.border_width = false, false, 0
    assert(async.wait_for_condition(function() return rc._committed_size ~= nil end, 2, 0.02),
        'stale client did not enter committed_size mismatch')
    local mismatch_count = #read_history(history3)
    async.sleep(0.12)
    local early_count = #read_history(history3)
    assert(early_count == mismatch_count,
        string.format('configure_retry fired too early: %d -> %d configures within 120ms',
            mismatch_count, early_count))
    -- The first retry comes 250 ms after the mismatch. A one second interval
    -- would miss this window.
    assert(async.wait_for_condition(function()
        return #read_history(history3) > mismatch_count
    end, 0.6, 0.02), 'configure_retry sent no retry within 600 ms of the quiet check')
    -- The second comes 500 ms later and the client takes it. Retries one
    -- second apart need about two seconds.
    assert(async.wait_for_condition(function() return rc.valid and rc._committed_size == nil end, 1.3, 0.05),
        'configure_retry did not recover the stale client within 1.3 s of the first retry')

    rc:kill()
    assert(async.wait_for_condition(function() return not rc.valid end, 3, 0.02))
    for _, path in ipairs({report, bounds, history, report2, report3, bounds3, history3}) do
        os.remove(path)
    end
    io.stderr:write('[PASS] tag snap, target-only animation configures, and configure_retry backoff\n')
    runner.done()
end)
