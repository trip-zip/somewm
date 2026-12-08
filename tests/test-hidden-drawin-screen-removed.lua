-- A hidden drawin follows its screen's removal like a visible one.
-- globalconf.drawins holds only visible drawins, so a popup that was closed
-- on an output that is then unplugged kept the removed screen, was declared
-- under no screen and never showed again, wherever it was placed. The same
-- held when the last screen went away (undocking with the internal output
-- off) and a new one appeared, for open and closed popups.
local runner = require('_runner')
local awful = require('awful')
local wibox = require('wibox')

if not awesome._test_add_output then
    return runner.skip('awesome._test_add_output not available')
end

local internal, external, popup, open_popup

local function inside(g, s)
    local b = s.geometry
    return g.x >= b.x and g.y >= b.y and g.x + g.width <= b.x + b.width
        and g.y + g.height <= b.y + b.height
end

-- Whether the textbox labelled label is in the last frame solved for s
local function drawn_on(s, label)
    return awesome._clay_tree(s):find(('text %q'):format(label), 1, true) ~= nil
end

local function find_external()
    for s in screen do
        if s.output ~= internal then return s.output end
    end
end

-- Show popup on screen s(), wait some frames, check it is drawn there and
-- close it again
local function shown_on(s, what)
    return {
        function()
            popup.screen = s()
            popup.visible = true
            return true
        end,
        function(n)
            if n < 3 then return end
            local g = popup:geometry()
            assert(inside(g, s()), ('%s: popup at %d,%d %dx%d, not on %s')
                :format(what, g.x, g.y, g.width, g.height, s().output.name))
            assert(drawn_on(s(), 'popup'), what .. ': popup not drawn on ' .. s().output.name)
            popup.visible = false
            io.stderr:write('[PASS] ' .. what .. '\n')
            return true
        end,
    }
end

local steps = {
    function()
        internal = screen[1].output
        assert(awesome._test_add_output(800, 600))
        return true
    end,
    function()
        if screen.count() < 2 then return end
        external = find_external()
        popup = awful.popup {
            visible = false,
            placement = awful.placement.top_right,
            widget = wibox.container.margin(wibox.widget.textbox('popup'), 8, 8, 8, 8),
        }
        return true
    end,
}
local function append(list)
    for _, step in ipairs(list) do steps[#steps + 1] = step end
end

-- Unplugging the output a closed popup was last shown on
append(shown_on(function() return external.screen end, 'popup shown on external output'))
append {
    function()
        external.enabled = false
        return true
    end,
    function()
        return screen.count() == 1 or nil
    end,
}
append(shown_on(function() return screen[1] end,
    'closed popup shows on the remaining screen after an unplug'))

-- Undocking with the internal output off: no screen is left for a moment
append {
    function()
        assert(awesome._test_add_output(800, 600))
        return true
    end,
    function()
        if screen.count() < 2 then return end
        external = find_external()
        return true
    end,
}
append(shown_on(function() return external.screen end, 'popup shown on new external output'))
append {
    function()
        -- A second popup stays open throughout
        open_popup = awful.popup {
            screen = external.screen,
            placement = awful.placement.top_left,
            widget = wibox.container.margin(wibox.widget.textbox('open'), 8, 8, 8, 8),
        }
        return true
    end,
    function(n)
        if n < 3 then return end
        assert(inside(open_popup:geometry(), external.screen), 'open popup not on external output')
        internal.enabled = false
        return true
    end,
    function()
        if screen.count() ~= 1 then return end
        -- With no output, no frames drive the runner, so a new output
        -- appears in this same step. (Re-enabling a disabled headless
        -- output from here hangs.)
        external.enabled = false
        assert(screen.count() == 0, 'external screen still present')
        assert(awesome._test_add_output(640, 480))
        return true
    end,
}
append(shown_on(function() return screen[1] end,
    'closed popup shows on the screen added after zero screens'))
append {
    function(n)
        local g = open_popup:geometry()
        assert(inside(g, screen[1]), ('open popup at %d,%d %dx%d, not on %s')
            :format(g.x, g.y, g.width, g.height, screen[1].output.name))
        -- The geometry is cached, so check that it is drawn there too
        if not drawn_on(screen[1], 'open') then
            assert(n < 10, 'open popup not drawn on ' .. screen[1].output.name)
            return
        end
        io.stderr:write('[PASS] open popup moves to the screen added after zero screens\n')
        return true
    end,
}

runner.run_steps(steps)
