---------------------------------------------------------------------------
-- Test: a handler that runs during an unplug may write an output's scale
--
-- A config that reapplies its output settings on every hotplug writes
-- o.scale from inside the output "removed" handler, or from a screen "list"
-- handler. While those handlers run, the unplugged output must already be
-- gone for the rest of the compositor: no screen may be created for it,
-- and the next plug-in must work.
---------------------------------------------------------------------------

local runner = require("_runner")

if not awesome._test_add_output or not awesome._test_remove_output then
    io.stderr:write("SKIP: headless output helpers not available\n")
    io.stderr:write("Test finished successfully.\n")
    awesome.quit()
    return
end

local initial_screens = screen.count()
local name
local screens_added = 0
local handler_runs = 0

local function count_screen_added()
    screens_added = screens_added + 1
end

-- Same shape as a user's "reapply my layout" handler: rewrite the scale of
-- every output that is not the one going away, with the value it has.
local function rewrite_scales()
    handler_runs = handler_runs + 1
    for o in output do
        if o.name ~= name then
            o.scale = o.scale
        end
    end
end

local function plug(count)
    if count == 1 then
        name = awesome._test_add_output(800, 600)
        assert(name, "_test_add_output returned nil")
    end
    if screen.count() < initial_screens + 1 then return end
    return true
end

-- Removal is synchronous, so the state can be checked right after it.
local function unplug_with(class, signal)
    return function()
        handler_runs, screens_added = 0, 0
        class.connect_signal(signal, rewrite_scales)
        screen.connect_signal("added", count_screen_added)
        local found = awesome._test_remove_output(name)
        screen.disconnect_signal("added", count_screen_added)
        class.disconnect_signal(signal, rewrite_scales)

        assert(found, "_test_remove_output did not find " .. tostring(name))
        assert(handler_runs > 0, signal .. " handler did not run")
        assert(screens_added == 0, string.format(
            "%d screen(s) were added while an output was being removed (%s)",
            screens_added, signal))
        assert(screen.count() == initial_screens, string.format(
            "expected %d screen(s) after the unplug, got %d (%s)",
            initial_screens, screen.count(), signal))
        return true
    end
end

runner.run_steps({
    plug,
    unplug_with(output, "removed"),
    -- The next plug-in still works.
    plug,
    unplug_with(screen, "list"),
    plug,
    unplug_with(output, "removed"),
}, { kill_clients = false })

-- vim: filetype=lua:expandtab:shiftwidth=4:tabstop=8:softtabstop=4:textwidth=80
