---------------------------------------------------------------------------
-- Test: locking via ext-session-lock clears keyboard focus off the pre-lock
-- client immediately, before any lock surface exists.
--
-- client_focus_refresh() skips clearing seat focus while locked so an eager
-- lock surface keeps focus. locksession() must clear seat keyboard focus
-- itself. Otherwise a client that requests surfaces after `locked` leaves
-- keyboard input going to the old window until a surface arrives.
---------------------------------------------------------------------------

local runner = require("_runner")
local awful = require("awful")
local utils = require("_utils")

local LOCK_CLIENT = utils.binary_or_skip("./build-test/test-session-lock-client")
local XDG_CLIENT = utils.binary_or_skip("./build-test/test-pointer-logger")

if not awful.spawn.with_line_callback then
    return runner.skip("awful.spawn.with_line_callback not available")
end

if not LOCK_CLIENT or not XDG_CLIENT then
    return
end

local focused = nil
local xdg_pid, lock_pid, said_locked = nil, nil, false

runner.run_steps({
    function()
        xdg_pid = awful.spawn({ XDG_CLIENT, "--app-id", "lock_focus_clear", "--marker", "/dev/null" })
        assert(type(xdg_pid) == "number", "xdg spawn failed: " .. tostring(xdg_pid))
        return true
    end,

    function(count)
        if #client.get() < 1 then
            assert(count < 60, "test client never mapped")
            return nil
        end
        local c = client.get()[1]
        if client.focus ~= c then
            c:activate({})
            return nil
        end
        if not c:has_keyboard_focus() then
            assert(count < 60, "test client never got seat keyboard focus")
            return nil
        end
        focused = c
        return true
    end,

    function()
        lock_pid = awful.spawn.with_line_callback({ LOCK_CLIENT, "--no-surfaces" }, {
            stdout = function(line)
                io.stderr:write("[client] " .. line .. "\n")
                if line == "locked" then said_locked = true end
            end,
            stderr = function(line)
                io.stderr:write("[client stderr] " .. line .. "\n")
            end,
        })
        assert(type(lock_pid) == "number", "lock spawn failed: " .. tostring(lock_pid))
        return true
    end,

    function(count)
        if not said_locked then
            assert(count < 60, "the lock client never received locked")
            return nil
        end
        return true
    end,

    -- Give refresh cycles a chance to run. The pre-lock client must not retain
    -- seat keyboard focus while locked without a lock surface.
    function(count)
        assert(not focused:has_keyboard_focus(),
            "pre-lock client kept keyboard focus while locked without a lock surface")
        if count < 5 then return nil end
        io.stderr:write("[PASS] pre-lock client lost keyboard focus before any lock surface\n")
        return true
    end,

    function()
        os.execute("kill -USR1 " .. lock_pid .. " 2>/dev/null")
        return true
    end,

    function(count)
        if not focused:has_keyboard_focus() then
            assert(count < 60, "pre-lock client did not regain keyboard focus after unlock")
            return nil
        end
        io.stderr:write("[PASS] pre-lock client regained keyboard focus on unlock\n")
        return true
    end,

    function()
        os.execute("kill -TERM " .. xdg_pid .. " 2>/dev/null")
        return true
    end,

    function(count)
        if #client.get() > 0 then
            assert(count < 60, "test client did not terminate")
            return nil
        end
        return true
    end,
}, { kill_clients = false })
