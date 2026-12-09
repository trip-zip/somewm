-- luacheck: globals selection
---------------------------------------------------------------------------
-- Test: selection.watcher, selection.acquire and selection.getter deliver
-- selection_changed, request, release, data and data_end to a config
--
-- Every round trip reads the config's own acquire through a getter, so no
-- client is spawned. release and a getter's early data_end arrive from the
-- event loop, after the call that caused them has returned.
--
-- Run: make test-one TEST=tests/test-selection-signals.lua
---------------------------------------------------------------------------

local runner = require("_runner")

local watcher
local changes = {}
local acquires = {}
local releases = {}
local requests = {}
local payload = "hello"
local reader, earlier_readers = nil, {}

local function acquire(sel)
    local a = selection.acquire{ selection = sel or "CLIPBOARD", mime_types = { "text/plain" } }
    acquires[#acquires + 1] = a
    releases[a] = 0
    a:connect_signal("release", function(self)
        releases[self] = releases[self] + 1
    end)
    return a
end

-- text() returns what to send, or nil to leave the transfer unanswered.
local function serve(a, text)
    a:connect_signal("request", function(self, target, transfer)
        requests[#requests + 1] = { self = self, target = target, mime_type = transfer.mime_type }
        local data = text()
        if data then transfer:send{ data = data } end
    end)
end

local function read(target, sel)
    local r = { chunks = {}, ends = 0 }
    r.getter = selection.getter{ selection = sel or "CLIPBOARD", target = target }
    r.getter:connect_signal("data", function(_, chunk) r.chunks[#r.chunks + 1] = chunk end)
    r.getter:connect_signal("data_end", function() r.ends = r.ends + 1 end)
    earlier_readers[#earlier_readers + 1] = r
    return r
end

-- A reader that finished earlier must not hear data_end again.
local function check_earlier_readers()
    for i, r in ipairs(earlier_readers) do
        assert(r.ends <= 1, "reader " .. i .. " received data_end " .. r.ends .. " times")
    end
end

local a1, a2, a3, a4, outer, inner, p, pw
local primary_changes = {}
local reacquired = false
local arm_changed_acquire = false

local steps = {
    -- 1. An active watcher hears the config acquire the clipboard.
    function()
        watcher = selection.watcher("CLIPBOARD")
        watcher:connect_signal("selection_changed", function(_, has_owner)
            changes[#changes + 1] = has_owner
        end)
        watcher:connect_signal("selection_changed", function()
            if arm_changed_acquire then
                arm_changed_acquire = false
                inner = acquire()
            end
        end)
        watcher.active = true

        a1 = acquire()
        serve(a1, function() return payload end)
        assert(a1.active == true, "a1.active is " .. tostring(a1.active))
        assert(#changes == 1 and changes[1] == true,
            "selection_changed: " .. #changes .. " calls, first " .. tostring(changes[1]))
        return true
    end,

    -- 2. Round trip through the config's own acquire.
    function(count)
        if count == 1 then reader = read("text/plain") end
        if reader.ends == 0 then return end
        assert(#requests == 1, "request ran " .. #requests .. " times")
        local r = requests[1]
        assert(r.self == a1, "request was emitted on " .. tostring(r.self))
        assert(r.target == "text/plain", "request target " .. tostring(r.target))
        assert(r.mime_type == "text/plain", "transfer.mime_type " .. tostring(r.mime_type))
        local got = table.concat(reader.chunks)
        assert(got == "hello", "getter read '" .. got .. "'")
        assert(reader.ends == 1, "data_end ran " .. reader.ends .. " times")
        return true
    end,

    -- 3. A 1 MiB payload is more than a pipe holds.
    function(count)
        if count == 1 then
            check_earlier_readers()
            payload = string.rep("0123456789abcdef", 65536)
            reader = read("text/plain")
        end
        if reader.ends == 0 then return end
        local got = table.concat(reader.chunks)
        assert(#got == #payload, "read " .. #got .. " bytes of " .. #payload)
        assert(got == payload, "the 1 MiB payload came back changed")
        assert(#requests == 2, "request ran " .. #requests .. " times")
        return true
    end,

    -- 4. A request nobody answers ends when the transfer is collected.
    function(count)
        if count == 1 then
            check_earlier_readers()
            payload = nil
            reader = read("text/plain")
        end
        collectgarbage("collect")
        if reader.ends == 0 then return end
        assert(#requests == 3, "request ran " .. #requests .. " times")
        assert(#reader.chunks == 0, "data ran " .. #reader.chunks .. " times")
        return true
    end,

    -- 5. A target the clipboard does not offer ends at once, after the
    -- constructor has returned.
    function(count)
        if count == 1 then
            check_earlier_readers()
            reader = read("image/png")
            assert(reader.ends == 0, "data_end ran inside the constructor")
        end
        if reader.ends == 0 then return end
        assert(#reader.chunks == 0, "data ran " .. #reader.chunks .. " times")
        assert(#requests == 3, "request ran for a target nobody offered")
        return true
    end,

    -- 6. release(): active drops at once, selection_changed runs inside the
    -- call, release runs after it.
    function(count)
        if count == 1 then
            check_earlier_readers()
            a1:release()
            assert(a1.active == false, "a1.active is " .. tostring(a1.active) .. " after release()")
            assert(releases[a1] == 0, "release ran inside release()")
            assert(#changes == 2 and changes[2] == false,
                "selection_changed: " .. #changes .. " calls, last " .. tostring(changes[#changes]))
        end
        if releases[a1] == 0 then return end
        assert(releases[a1] == 1, "release ran " .. releases[a1] .. " times")
        return true
    end,

    function(count)
        if count == 1 then reader = read("text/plain") end
        if reader.ends == 0 then return end
        assert(#reader.chunks == 0, "data ran on an empty clipboard")
        assert(#requests == 3, "request ran on a released acquire")
        return true
    end,

    -- 7. A second acquire replaces the first.
    function(count)
        if count == 1 then
            check_earlier_readers()
            a2 = acquire()
            a3 = acquire()
            assert(a2.active == false, "a2.active is " .. tostring(a2.active))
            assert(a3.active == true, "a3.active is " .. tostring(a3.active))
        end
        if releases[a2] == 0 then return end
        assert(releases[a2] == 1, "release ran " .. releases[a2] .. " times on a2")
        assert(releases[a3] == 0, "release ran on a3")
        return true
    end,

    -- 8. A release handler that acquires again.
    function(count)
        if count == 1 then
            a3:connect_signal("release", function()
                if not reacquired then
                    reacquired = true
                    a4 = acquire()
                end
            end)
            a3:release()
        end
        if not a4 then return end
        assert(a4.active == true, "a4.active is " .. tostring(a4.active))
        assert(a3.active == false, "a3.active is " .. tostring(a3.active))
        assert(releases[a3] == 1, "release ran " .. releases[a3] .. " times on a3")
        return true
    end,

    -- 9. A selection_changed handler that acquires while an acquire is
    -- being created.
    function(count)
        if count == 1 then
            arm_changed_acquire = true
            outer = acquire()
            assert(inner, "the selection_changed handler did not acquire")
            assert(inner.active == true, "inner.active is " .. tostring(inner.active))
            assert(outer.active == false, "outer.active is " .. tostring(outer.active))
            assert(a4.active == false, "a4.active is " .. tostring(a4.active))
        end
        if releases[outer] == 0 or releases[a4] == 0 then return end
        assert(releases[outer] == 1, "release ran " .. releases[outer] .. " times on outer")
        assert(releases[a4] == 1, "release ran " .. releases[a4] .. " times on a4")
        assert(releases[inner] == 0, "release ran on inner")
        assert(inner.active == true, "inner.active is " .. tostring(inner.active))
        return true
    end,

    -- 10. The same round trip on PRIMARY.
    function(count)
        if count == 1 then
            pw = selection.watcher("PRIMARY")
            pw:connect_signal("selection_changed", function(_, has_owner)
                primary_changes[#primary_changes + 1] = has_owner
            end)
            pw.active = true
            local before = #changes
            p = acquire("PRIMARY")
            serve(p, function() return "primary text" end)
            assert(p.active == true, "p.active is " .. tostring(p.active))
            assert(#primary_changes == 1 and primary_changes[1] == true,
                "PRIMARY selection_changed: " .. #primary_changes .. " calls")
            assert(#changes == before, "the CLIPBOARD watcher heard a PRIMARY change")
            assert(inner.active == true, "acquiring PRIMARY released the clipboard")
            reader = read("text/plain", "PRIMARY")
        end
        if reader.ends == 0 then return end
        local got = table.concat(reader.chunks)
        assert(got == "primary text", "PRIMARY getter read '" .. got .. "'")
        assert(requests[#requests].self == p, "request was not emitted on the PRIMARY acquire")
        return true
    end,

    -- 11. An inactive watcher hears nothing.
    function()
        check_earlier_readers()
        watcher.active = false
        assert(watcher.active == false, "watcher.active is " .. tostring(watcher.active))
        local before = #changes
        acquire()
        assert(#changes == before, "an inactive watcher ran " .. (#changes - before) .. " times")
        return true
    end,

    function(count)
        if count == 1 then
            for _, a in ipairs(acquires) do
                if a.active then a:release() end
            end
            pw.active = false
        end
        for i, a in ipairs(acquires) do
            assert(a.active == false, "acquire " .. i .. " is still active")
            if releases[a] == 0 then return end
        end
        assert(watcher.active == false and pw.active == false, "a watcher is still active")
        return true
    end,
}

runner.run_steps(steps)
