---------------------------------------------------------------------------
-- Test: somewm.memory.stats() reports the compositor's own byte counts
--
-- raster_bytes is checked against the per-output "raster_bytes N" headers
-- of awesome._clay_tree(), read in the same step so both see one frame.
-- lua_bytes is checked against collectgarbage("count") with the collector
-- stopped, and wallpaper_bytes against the surface root.wallpaper() returns.
--
-- Run: make test-one TEST=tests/test-memory-stats.lua
---------------------------------------------------------------------------

local runner = require("_runner")
local wibox = require("wibox")
local gcolor = require("gears.color")
local cairo = require("lgi").cairo
local memory = require("somewm").memory

local probe

local function whole(value, what)
    assert(type(value) == "number", what .. " is " .. type(value) .. ", not a number")
    assert(value >= 0 and value == math.floor(value),
        what .. " is not a whole non-negative number: " .. tostring(value))
end

-- stats() and the dump are read with nothing between them, so both report
-- the same frame.
local function check_raster(what)
    local m = memory.stats()
    local dump = awesome._clay_tree()
    local sum, outputs = 0, 0
    for bytes in dump:gmatch("raster_bytes (%d+)") do
        sum = sum + tonumber(bytes)
        outputs = outputs + 1
    end
    assert(outputs > 0, "the dump has no raster_bytes header")
    assert(m.raster_bytes == sum, string.format(
        "%s: raster_bytes %s, the dump sums to %d over %d outputs\n%s",
        what, tostring(m.raster_bytes), sum, outputs, dump))
    io.stderr:write(string.format("[PASS] %s: raster_bytes %d over %d outputs\n",
        what, sum, outputs))
end

local steps = {
    function()
        local m = memory.stats()
        assert(type(m) == "table", "stats() returned " .. type(m))
        for _, field in ipairs({"lua_bytes", "raster_bytes", "arena_bytes", "wallpaper_bytes"}) do
            whole(m[field], field)
        end

        assert(m.arena_bytes > 0, "arena_bytes is 0")
        assert(type(m.rss_bytes) == "number" and m.rss_bytes > 1048576,
            "rss_bytes is " .. tostring(m.rss_bytes))

        if m.malloc ~= nil then
            assert(type(m.malloc) == "table", "malloc is " .. type(m.malloc))
            whole(m.malloc.used_bytes, "malloc.used_bytes")
            whole(m.malloc.free_bytes, "malloc.free_bytes")
        end

        local fields = {}
        for k, v in pairs(m) do
            if type(v) == "table" then
                local inner = {}
                for ik, iv in pairs(v) do inner[#inner + 1] = ik .. "=" .. tostring(iv) end
                table.sort(inner)
                v = "{ " .. table.concat(inner, ", ") .. " }"
            end
            fields[#fields + 1] = k .. "=" .. tostring(v)
        end
        table.sort(fields)
        io.stderr:write("[STATS] " .. table.concat(fields, " ") .. "\n")
        return true
    end,

    function()
        check_raster("the first frame")
        return true
    end,

    function()
        collectgarbage("stop")
        local ok, m = pcall(memory.stats)
        local counted = collectgarbage("count") * 1024
        collectgarbage("restart")
        assert(ok, m)
        assert(math.abs(m.lua_bytes - counted) < 65536, string.format(
            "lua_bytes %d, collectgarbage counts %d", m.lua_bytes, counted))
        return true
    end,

    function()
        root.wallpaper(gcolor("#123456"))
        local surface = cairo.Surface(root.wallpaper(), true)
        local bytes = surface:get_stride() * surface:get_height()
        local m = memory.stats()
        assert(bytes > 0, "the wallpaper surface has no bytes")
        assert(m.wallpaper_bytes == bytes, string.format(
            "wallpaper_bytes %d, the surface holds %d", m.wallpaper_bytes, bytes))
        return true
    end,

    function(count)
        if count == 1 then
            probe = wibox {
                x = 40, y = 40, width = 200, height = 30, visible = true,
                widget = wibox.widget.textbox("memory probe"),
            }
        end
        if awesome._clay_tree():find('text "memory probe"', 1, true) then
            check_raster("with a wibox")
            return true
        end
        assert(count < 20, "the wibox never reached the dump")
    end,

    function()
        probe.visible = false
        return true
    end,
}

runner.run_steps(steps)
