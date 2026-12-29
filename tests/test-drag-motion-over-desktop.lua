-- While a drag is over the desktop, its source gets the motion in its own
-- coordinates. A redraw refreshes the pointer without a mouse event, and
-- the motion it sends still carries a time.
local runner = require('_runner')
local async = require('_async')
local awful = require('awful')
local wibox = require('wibox')
local probe = require('_pointer_probe')

if probe.missing() then return end

runner.run_async(function()
    local w = probe.wayland('drag_source', {x = 300, y = 200, width = 400, height = 300}, '--drag-icon')
    awful.titlebar(w.c, {size = 24, position = 'top'})
    w.c.border_width = 3
    local box = wibox{x = 20, y = 20, width = 50, height = 50, visible = true, bg = '#ff0000'}
    async.sleep(0.3)

    local g = w.c:geometry()
    local ox, oy = g.x + 3, g.y + 3 + 24
    local x, y = g.x - 100, g.y - 60
    probe.drag(ox + 100, oy + 100, x, y, 1500)
    local want = '^drag_motion %d+ ' .. string.format('%d %d', x - ox, y - oy):gsub('%-', '%%-') .. '$'
    assert(probe.wait_for(w, want), 'no drag motion at ' .. want .. ', got:\n'
        .. table.concat(probe.lines(w), '\n'))

    for i = 1, 5 do
        box.x = 20 + i * 5
        async.sleep(0.05)
    end
    assert(probe.count(w, '^drag_motion 0 ') == 0,
        probe.count(w, '^drag_motion 0 ') .. ' drag motions with time 0')

    assert(async.wait_for_condition(function()
        return not mouse.coords().buttons[1]
    end, 5, 0.02), 'drag button did not release')
    box.visible = false
    probe.reset()
    runner.done()
end)
