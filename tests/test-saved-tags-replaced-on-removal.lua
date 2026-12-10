-- luacheck: globals screen output
---------------------------------------------------------------------------
-- Removing the same output twice without a restore in between replaces its
-- awful.permissions.saved_tags list instead of appending to it.
--
-- Run with: HEADLESS=1 WLR_HEADLESS_OUTPUTS=2 ./tests/run-integration.sh
--     tests/test-saved-tags-replaced-on-removal.lua
---------------------------------------------------------------------------

local runner = require("_runner")
local awful = require("awful")

if screen.count() < 2 then
    io.stderr:write("SKIP: test-saved-tags-replaced-on-removal requires two outputs\n")
    io.stderr:write("Test finished successfully.\n")
    awesome.quit()
    return
end

local name = screen[2].output.name
local n = #screen[2].tags

local function saved_count()
    local saved = awful.permissions.saved_tags[name]
    return saved and #saved or 0
end

local steps = {
    function()
        assert(n > 0, "screen 2 has no tags")
        output[2].enabled = false
        return true
    end,

    function()
        if screen.count() > 1 then return end
        assert(saved_count() == n,
            "first removal saved " .. saved_count() .. " tags, expected " .. n)
        output[2].enabled = true
        return true
    end,

    function()
        for s in screen do
            if s.output and s.output.name == name and #s.tags == n then
                output[2].enabled = false
                return true
            end
        end
    end,

    function()
        if screen.count() > 1 then return end
        assert(saved_count() == n,
            "second removal left " .. saved_count() .. " saved tags, expected " .. n)
        output[2].enabled = true
        return true
    end,

    function()
        if screen.count() < 2 then return end
        return true
    end,
}

runner.run_steps(steps)

-- vim: filetype=lua:expandtab:shiftwidth=4:tabstop=8:softtabstop=4:textwidth=80
