---------------------------------------------------------------------------
-- Test: the bundled lockscreen keeps its password UI through output loss
--
--   1. The screen holding the password UI is removed while another screen
--      remains. The UI moves to the remaining screen, whose cover is hidden,
--      and after unlock nothing of the lock is left on it.
--   2. Every output goes away (a single monitor that drops off the bus when
--      DPMS turns it off). awesome.lock() still works with no screen, and
--      the screen that comes back gets the password UI, not a cover.
--
-- The checks read what each output draws, from awesome._clay_tree(s): while
-- locked a screen-sized WIBOX in band 220 is the password surface and one in
-- band 210 a cover. Any other screen-sized WIBOX is a leftover; a cover that
-- was never hidden shows up after unlock as an ordinary ontop one (band 80).
---------------------------------------------------------------------------

local runner = require("_runner")
local lock = require("_lock_helper")
local lockscreen = require("lockscreen")

if not awesome._test_add_output then
    return runner.skip("awesome._test_add_output not available")
end

local PASSWORD_BAND, COVER_BAND = 220, 210

-- Bands of the screen-sized wiboxes drawn on a screen.
local function lock_bands(s)
    local g = s.geometry
    local size = string.format("%dx%d+%d+%d", g.width, g.height, g.x, g.y)
    local bands = {}
    local dump = awesome._clay_tree(s)
    for line in dump:gmatch("[^\n]+") do
        if line:match("^  WIBOX ") and line:find(size, 1, true) then
            bands[#bands + 1] = tonumber(line:match(" band (%d+)"))
        end
    end
    return bands, dump
end

local function count(bands, band)
    local n = 0
    for _, b in ipairs(bands) do
        if b == band then n = n + 1 end
    end
    return n
end

-- Assert how many password surfaces and covers a screen shows, and nothing
-- else screen-sized.
local function expect(s, passwords, covers, what)
    local bands, dump = lock_bands(s)
    if count(bands, PASSWORD_BAND) ~= passwords or count(bands, COVER_BAND) ~= covers
        or #bands ~= passwords + covers then
        io.stderr:write(dump, "\n")
        error(string.format("%s: want %d password surface(s) and %d cover(s), got bands {%s}",
            what, passwords, covers, table.concat(bands, ", ")))
    end
end

-- Every screen shows exactly one lock wibox: one screen the password
-- surface, every other one a cover. Returns the password screen.
local function expect_layout(what)
    local holder
    for s in screen do
        local bands = lock_bands(s)
        if count(bands, PASSWORD_BAND) == 1 then
            assert(not holder, what .. ": more than one password surface")
            holder = s
            expect(s, 1, 0, what)
        else
            expect(s, 0, 1, what)
        end
    end
    assert(holder, what .. ": no screen shows the password UI")
    return holder
end

local start_count, left, right

runner.run_steps({
    function()
        start_count = screen.count()
        assert(awesome._test_add_output(800, 600), "_test_add_output failed")
        return true
    end,

    function(n)
        if screen.count() < start_count + 1 then
            assert(n < 20, "the new screen never appeared")
            return nil
        end
        for s in screen do
            if not left or s.geometry.x < left.geometry.x then left = s end
            if not right or s.geometry.x > right.geometry.x then right = s end
        end
        -- The password UI starts on the rightmost screen, so removing it
        -- has to turn another screen's cover into the password screen.
        lockscreen.init({ lock_screen = function() return right end })
        awesome.lock()
        assert(awesome.locked, "should be locked")
        return true
    end,

    function(n)
        if n < 2 then return nil end -- let a frame draw the surfaces
        assert(expect_layout("while locked") == right, "the password UI is not on the right screen")
        return true
    end,

    -- Case 1: remove the screen that holds the password UI.
    function()
        right.output.enabled = false
        return true
    end,

    function(n)
        if screen.count() ~= start_count or n < 2 then
            assert(n < 20, "the right screen was never removed")
            return nil
        end
        expect_layout("after the password screen was removed")
        io.stderr:write("[PASS] the password UI moved to a remaining screen, its cover is gone\n")
        awesome.authenticate(lock.TEST_PASSWORD)
        awesome.unlock()
        assert(not awesome.locked, "should be unlocked")
        return true
    end,

    function(n)
        if n < 2 then return nil end
        for s in screen do
            expect(s, 0, 0, "screen " .. s.index .. " after unlock")
        end
        io.stderr:write("[PASS] nothing of the lock is left after unlock\n")
        return true
    end,

    -- Case 2: remove every screen, lock with none, then add one. With no
    -- output there are no frames to drive the runner, so it all happens in
    -- one step.
    function()
        local all = {}
        for s in screen do all[#all + 1] = s end
        for _, s in ipairs(all) do s.output.enabled = false end
        assert(screen.count() == 0, "a screen is still present")
        assert(awesome.lock() == true, "awesome.lock() failed with no screen")
        assert(awesome.locked, "should be locked with no screen")
        assert(awesome._test_add_output(640, 480), "_test_add_output failed")
        return true
    end,

    function(n)
        if screen.count() < 1 or n < 2 then
            assert(n < 20, "the new screen never appeared")
            return nil
        end
        expect(screen[1], 1, 0, "the returning screen")
        io.stderr:write("[PASS] locking with no screen works, the returning screen got the password UI\n")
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
