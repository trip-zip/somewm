---------------------------------------------------------------------------
-- Test: the bundled lockscreen shows PAM's message, the delay countdown and
-- the failed attempt count
--
-- Keys go through the _keygrabber.inject test helper to the lockscreen's
-- keygrabber. The TEST_PAM stub fails "testlocked" with a message and
-- "testdelay" with a 1 s delay.
---------------------------------------------------------------------------

local runner = require("_runner")
local lock = require("_lock_helper")
local lockscreen = require("lockscreen")

local s = screen[1]

local function press(name)
    assert(_keygrabber.inject(name, true))
    assert(_keygrabber.inject(name, false))
end

local function type_line(text)
    for c in text:gmatch(".") do
        press(c)
    end
    press("Return")
end

local function wait_for_text(want)
    return function(count)
        local dump = awesome._clay_tree(s)
        if dump:find(want, 1, true) then return true end
        assert(count < 45, "the lock dump never showed " .. want .. "\n" .. dump)
    end
end

runner.run_steps({
    function()
        lockscreen.init()
        assert(awesome.lock() == true, "lock should succeed")
        return true
    end,

    function()
        type_line("testlocked")
        return true
    end,

    wait_for_text("Account locked (test)"),

    -- The second Return comes before the first attempt has a result. It must
    -- not count as a failed attempt.
    function()
        type_line("testdelay")
        press("Return")
        return true
    end,

    wait_for_text("Try again in"),

    wait_for_text("Enter password to unlock (2 failed attempts)"),

    function()
        type_line(lock.TEST_PASSWORD)
        return true
    end,

    function()
        if awesome.locked then return end
        return true
    end,

    function()
        lock.teardown()
        return true
    end,
}, { kill_clients = false, wait_per_step = 5 })

-- vim: filetype=lua:expandtab:shiftwidth=4:tabstop=8:softtabstop=4:textwidth=80
