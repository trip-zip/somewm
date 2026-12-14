---------------------------------------------------------------------------
-- Test: the bundled lockscreen keeps its password UI through output loss
--
-- Two ways the interactive surface could go missing while locked:
--
--   1. The screen holding it is removed and another screen remains. The
--      "removed" handler must move the UI to a screen that is still there,
--      not to the one being removed.
--   2. Every output goes away (a single monitor that drops off the bus when
--      DPMS turns it off) and one comes back. The returning screen must get
--      the password UI, not a cover, or nothing on screen can unlock.
---------------------------------------------------------------------------

local runner = require("_runner")
local lock = require("_lock_helper")
local lockscreen = require("lockscreen")

if not awesome._test_add_output then
    return runner.skip("awesome._test_add_output not available")
end

-- The module's per-screen surface table.
local function surfaces()
    for i = 1, 60 do
        local name, value = debug.getupvalue(lockscreen.init, i)
        if not name then break end
        if name == "surfaces" then return value end
    end
    error("lockscreen.init has no 'surfaces' upvalue")
end

-- The screen whose surface is the registered lock surface. The getter
-- returns the drawin, the module keeps the wibox around it.
local function interactive_screen()
    local current = awesome.lock_surface
    if not current then return nil end
    for s, wb in pairs(surfaces()) do
        if wb.drawin == current then return s end
    end
end

local first, second

runner.run_steps({
    function()
        lockscreen.init()
        first = screen[1]
        assert(awesome._test_add_output(800, 600), "_test_add_output failed")
        return true
    end,

    function(count)
        if screen.count() < 2 then
            assert(count < 20, "the second screen never appeared")
            return nil
        end
        for s in screen do
            if s ~= first then second = s end
        end
        assert(surfaces()[second], "no cover was made for the second screen")
        return true
    end,

    function()
        awesome.lock()
        assert(awesome.locked, "should be locked")
        assert(interactive_screen() == first,
            "the password UI should start on the first screen")
        return true
    end,

    -- Case 1: remove the screen that holds the password UI.
    function()
        first.output.enabled = false
        return true
    end,

    function(count)
        if screen.count() ~= 1 then
            assert(count < 20, "the first screen was never removed")
            return nil
        end
        local s = interactive_screen()
        assert(s, "no password UI after its screen was removed")
        assert(s == second, "the password UI is not on the remaining screen")
        io.stderr:write("[PASS] the password UI moved to the remaining screen\n")
        return true
    end,

    -- Case 2: remove the last screen, then add one. With no output there
    -- are no frames to drive the runner, so both happen in one step.
    function()
        second.output.enabled = false
        assert(screen.count() == 0, "a screen is still present")
        assert(awesome.locked, "removing every screen unlocked the session")
        assert(awesome._test_add_output(640, 480), "_test_add_output failed")
        return true
    end,

    function(count)
        if screen.count() < 1 then
            assert(count < 20, "the new screen never appeared")
            return nil
        end
        local s = interactive_screen()
        assert(s, "the returning screen has no password UI")
        assert(s == screen[1], "the password UI is not on the returning screen")
        io.stderr:write("[PASS] the returning screen got the password UI\n")
        return true
    end,

    function()
        awesome.authenticate(lock.TEST_PASSWORD)
        awesome.unlock()
        assert(not awesome.locked, "should be unlocked")
        lock.teardown()
        return true
    end,
}, { kill_clients = false })

-- vim: filetype=lua:expandtab:shiftwidth=4:tabstop=8:softtabstop=4:textwidth=80
