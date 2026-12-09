---------------------------------------------------------------------------
-- Test: awesome.authenticate() honors the failure delay PAM requests
--
-- The TEST_PAM stub fails "testdelay" with a 1 s delay. Until it ends,
-- authenticate() returns false without checking the password and without
-- emitting lock::auth_failed.
---------------------------------------------------------------------------

local runner = require("_runner")
local lock = require("_lock_helper")

local failures = 0
awesome.connect_signal("lock::auth_failed", function()
    failures = failures + 1
end)

runner.run_steps({
    function()
        lock.setup()
        assert(awesome.lock() == true, "lock should succeed")
        return true
    end,

    function()
        failures = 0
        assert(awesome.authenticate("testdelay") == false,
            "testdelay should fail")
        assert(failures == 1, "expected 1 auth_failed, got " .. failures)

        assert(awesome.authenticate(lock.TEST_PASSWORD) == false,
            "the right password should be refused during the delay")
        assert(failures == 1,
            "a refused attempt should not emit, got " .. failures)
        assert(awesome.locked, "should still be locked")
        return true
    end,

    -- The runner's step retry is the wait for the delay to end.
    function()
        if not awesome.authenticate(lock.TEST_PASSWORD) then return end
        assert(failures == 1, "expected no more auth_failed, got " .. failures)
        assert(awesome.unlock() == true, "unlock should succeed")
        assert(not awesome.locked, "should be unlocked")
        return true
    end,

    function()
        lock.teardown()
        return true
    end,
}, { wait_per_step = 5 })

-- vim: filetype=lua:expandtab:shiftwidth=4:tabstop=8:softtabstop=4:textwidth=80
