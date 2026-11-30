-- Tests easing curves (linear, ease_in, ease_out, ease_in_out, cubic bezier, Lua function),
-- delay, layout stagger, and mid-animation retargeting.
-- timeout: 45
local runner = require('_runner')
local async = require('_async')
local wibox = require('wibox')
local s = screen[1]

local function dump()
    return awesome._clay_tree(s)
end

local function box_width_at_y(y)
    for line in dump():gmatch('[^\n]+') do
        local w = line:match('wibox%.container%.background[^\n]-box %d+,' .. y .. ' (%d+)x%d+')
        if w then return tonumber(w) end
    end
end

runner.run_async(function()
    local duration = 1.6

    -- 1. Easing curves: ease_in vs linear vs ease_out vs cubic bezier vs Lua function.
    local ease_in_w = wibox.container.background(nil, '#ff0000')
    ease_in_w.forced_width, ease_in_w.forced_height = 50, 20
    ease_in_w.animation = {duration = duration, properties = 'width', easing = 'ease_in'}

    local linear_w = wibox.container.background(nil, '#00ff00')
    linear_w.forced_width, linear_w.forced_height = 50, 20
    linear_w.animation = {duration = duration, properties = 'width', easing = 'linear'}

    local ease_out_w = wibox.container.background(nil, '#0000ff')
    ease_out_w.forced_width, ease_out_w.forced_height = 50, 20
    ease_out_w.animation = {duration = duration, properties = 'width', easing = 'ease_out'}

    local bezier_w = wibox.container.background(nil, '#ffff00')
    bezier_w.forced_width, bezier_w.forced_height = 50, 20
    bezier_w.animation = {duration = duration, properties = 'width', easing = {0.9, 0.0, 1.0, 0.1}}

    local fn_w = wibox.container.background(nil, '#00ffff')
    fn_w.forced_width, fn_w.forced_height = 50, 20
    -- Custom curve that jumps to 0.8 immediately on t > 0 and finishes linearly.
    fn_w.animation = {duration = duration, properties = 'width', easing = function(t)
        return t <= 0 and 0 or (0.8 + 0.2 * t)
    end}

    local delay_w = wibox.container.background(nil, '#ff00ff')
    delay_w.forced_width, delay_w.forced_height = 50, 20
    delay_w.animation = {duration = 0.6, delay = 0.7, properties = 'width', easing = 'linear'}

    local col = wibox.layout.fixed.vertical(
        wibox.container.place(ease_in_w, 'left', 'top'),
        wibox.container.place(linear_w, 'left', 'top'),
        wibox.container.place(ease_out_w, 'left', 'top'),
        wibox.container.place(bezier_w, 'left', 'top'),
        wibox.container.place(fn_w, 'left', 'top'),
        wibox.container.place(delay_w, 'left', 'top')
    )
    local wb = wibox {screen = s, x = 0, y = 0, width = 400, height = 160,
        visible = true, ontop = true, shadow = false, widget = col}
    assert(async.wait_for_condition(function() return box_width_at_y(0) == 50 end, 2, 0.02))

    ease_in_w.forced_width = 350
    linear_w.forced_width = 350
    ease_out_w.forced_width = 350
    bezier_w.forced_width = 350
    fn_w.forced_width = 350
    delay_w.forced_width = 350

    async.sleep(0.45)
    local wi = box_width_at_y(0)
    local wl = box_width_at_y(20)
    local wo = box_width_at_y(40)
    local wbz = box_width_at_y(60)
    local wfn = box_width_at_y(80)
    local wd = box_width_at_y(100)

    assert(wi and wl and wo and wbz and wfn and wd, 'missing boxes at mid-sample:\n' .. dump())
    assert(wi < wl and wl < wo,
        string.format('expected ease_in(%d) < linear(%d) < ease_out(%d)', wi, wl, wo))
    assert(wbz < wl,
        string.format('expected slow-start cubic bezier(%d) < linear(%d)', wbz, wl))
    assert(wfn > wo,
        string.format('expected custom Lua easing(%d) > ease_out(%d)', wfn, wo))
    assert(wd == 50,
        string.format('delayed widget moved during delay window: %d', wd))

    -- Wait for delay to expire and confirm delayed widget moves, then all settle.
    async.sleep(0.55)
    local wd_mid = box_width_at_y(100)
    assert(wd_mid > 50 and wd_mid < 350,
        string.format('delayed widget did not animate after delay: %d', wd_mid))

    assert(async.wait_for_condition(function()
        return box_width_at_y(0) == 350 and box_width_at_y(100) == 350
    end, 2, 0.05), 'easing/delay widgets did not settle')

    -- 2. Retargeting mid-animation starts from currently displayed width (no jump back to 350 or snap to 50).
    linear_w.forced_width = 50
    async.sleep(0.5)
    local before_retarget = box_width_at_y(20)
    assert(before_retarget > 80 and before_retarget < 320,
        'linear_w not mid-animation before retarget: ' .. tostring(before_retarget))
    linear_w.forced_width = 350
    async.sleep(0.1)
    local right_after = box_width_at_y(20)
    assert(right_after >= before_retarget - 15 and right_after < 340,
        string.format('retarget jumped instead of continuing from displayed state: %d -> %d',
            before_retarget, right_after))
    assert(async.wait_for_condition(function() return box_width_at_y(20) == 350 end, 2.5, 0.05),
        'retargeted widget did not settle')

    -- 2b. Retargeting mid-motion with delay > 0 must NOT re-wait the delay in mid-air.
    delay_w.forced_width = 50
    async.sleep(0.95) -- past 0.7s delay, now mid-motion shrinking from 350 -> 50
    local before_delay_retarget = box_width_at_y(100)
    assert(before_delay_retarget > 70 and before_delay_retarget < 320,
        'delay_w not mid-motion before retarget: ' .. tostring(before_delay_retarget))
    delay_w.forced_width = 350
    async.sleep(0.25) -- well below 0.7s delay: must already be moving back toward 350!
    local after_delay_retarget = box_width_at_y(100)
    assert(after_delay_retarget > before_delay_retarget + 15,
        string.format('delayed retarget stalled in mid-air instead of reversing immediately: %d -> %d',
            before_delay_retarget, after_delay_retarget))
    assert(async.wait_for_condition(function() return box_width_at_y(100) == 350 end, 2.5, 0.05),
        'retargeted delayed widget did not settle')

    -- 2c. While a delay is the only thing running, the output declares no
    -- frames. The widget still starts when the delay ends.
    local function frames()
        return tonumber(awesome._clay_tree(s):match(' frames (%d+)'))
    end
    -- A widget reads 350 one frame before its transition ends, and a retarget
    -- in that frame is mid-motion: it skips the delay. Start from an idle output.
    local last
    assert(async.wait_for_condition(function()
        local now = frames()
        local idle = now == last
        last = now
        return idle
    end, 2, 0.05), 'the output kept declaring frames after the widgets settled')
    delay_w.forced_width = 50
    async.sleep(0.1)
    local waiting = frames()
    async.sleep(0.4)
    local declared = frames() - waiting
    assert(declared <= 3, 'a waiting delay declared ' .. declared .. ' frames in 0.4 s, width '
        .. box_width_at_y(100))
    assert(box_width_at_y(100) == 350, 'delayed widget moved inside its delay: ' .. box_width_at_y(100))
    async.sleep(0.5)
    local after_wait = box_width_at_y(100)
    assert(after_wait > 70 and after_wait < 340,
        'delayed widget not moving 0.3 s after its 0.7 s delay: ' .. after_wait)
    assert(async.wait_for_condition(function() return box_width_at_y(100) == 50 end, 2.5, 0.05),
        'delayed widget did not settle after its wait')

    wb.visible = false

    -- 3. Stagger on a layout: 3 children move with increasing delay.
    local c1 = wibox.container.background(nil, '#ff4444')
    local c2 = wibox.container.background(nil, '#44ff44')
    local c3 = wibox.container.background(nil, '#4444ff')
    for _, child in ipairs({c1, c2, c3}) do
        child.forced_width, child.forced_height = 40, 20
        child.animation = {duration = 0.6, properties = 'width', easing = 'linear'}
    end
    local staggered = wibox.layout.fixed.vertical(
        wibox.container.place(c1, 'left', 'top'),
        wibox.container.place(c2, 'left', 'top'),
        wibox.container.place(c3, 'left', 'top')
    )
    staggered.animation = {stagger = 0.35}
    local sb = wibox {screen = s, x = 0, y = 200, width = 400, height = 80,
        visible = true, ontop = true, shadow = false, widget = staggered}
    assert(async.wait_for_condition(function() return box_width_at_y(200) == 40 end, 2, 0.02))

    c1.forced_width, c2.forced_width, c3.forced_width = 300, 300, 300
    async.sleep(0.45)
    local s1 = box_width_at_y(200)
    local s2 = box_width_at_y(220)
    local s3 = box_width_at_y(240)
    assert(s1 > s2 and s2 >= s3 and s3 == 40,
        string.format('stagger did not cascade delays: c1=%s c2=%s c3=%s',
            tostring(s1), tostring(s2), tostring(s3)))

    assert(async.wait_for_condition(function()
        return box_width_at_y(200) == 300 and box_width_at_y(220) == 300 and box_width_at_y(240) == 300
    end, 2.5, 0.05), 'staggered children did not settle')

    sb.visible = false
    io.stderr:write('[PASS] easing curves, delay, stagger, and mid-animation retargeting\n')
    runner.done()
end)
