-- A redraw refreshes the pointer focus without a mouse event. The
-- mousegrabber callback runs on mouse events only, so not on a redraw.
-- luacheck: globals screen mousegrabber root
local runner = require('_runner')
local async = require('_async')
local wibox = require('wibox')

runner.run_async(function()
    local box = wibox{x = 300, y = 300, width = 50, height = 50, visible = true, bg = '#ff0000'}
    async.sleep(0.2)

    local calls, solves = 0, 0
    screen[1]:connect_signal('clay::solved', function() solves = solves + 1 end)
    mousegrabber.run(function()
        calls = calls + 1
        return true
    end, 'fleur')
    for i = 1, 5 do
        box.x = 300 + i * 5
        async.sleep(0.05)
    end
    assert(solves > 0, 'the moved wibox caused no redraw')
    assert(calls == 0, string.format('%d callbacks without a mouse event', calls))
    assert(mousegrabber.isrunning(), 'the grab ended without a mouse event')

    root.fake_input('motion_notify', true, 10, 0)
    assert(async.wait_for_condition(function() return calls == 1 end, 1, 0.02),
        string.format('%d callbacks after one motion, want 1', calls))

    mousegrabber.stop()
    box.visible = false
    runner.done()
end)
