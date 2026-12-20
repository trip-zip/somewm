---------------------------------------------------------------------------
--- How much of the process's memory somewm itself holds.
--
-- `stats()` returns byte counts read from totals the compositor already
-- keeps, at the moment of the call. arena_bytes is reserved address space
-- and most of it is not resident. The numbers overlap (the C heap contains
-- the rasters and, outside LuaJIT, the Lua heap), so they do not add up to
-- rss_bytes. rss_bytes and malloc can be nil.
--
-- Usage:
--     local m = require("somewm").memory.stats()
--     print(m.rss_bytes, m.raster_bytes)
--
-- @module somewm.memory
---------------------------------------------------------------------------

local capi = { awesome = awesome }

local memory = {}

--- Read the current byte counts.
--
-- Each call returns a new table and runs no garbage collection.
--
-- @treturn table The counts:
--
--   - `rss_bytes`: resident size of the process, or nil when
--     /proc/self/statm cannot be read.
--   - `lua_bytes`: the Lua heap of the calling state.
--   - `raster_bytes`: pixel buffers the renderer holds, summed over outputs.
--   - `arena_bytes`: layout arenas, summed over outputs. This is reserved
--     address space, mostly not resident.
--   - `wallpaper_bytes`: the wallpaper surface, 0 when none is set.
--   - `malloc`: a table with `used_bytes` and `free_bytes` from glibc, or nil
--     on a libc without mallinfo2. glibc counts its main arena only, so
--     allocations other threads make in their own arenas are missing.
-- @staticfct somewm.memory.stats
function memory.stats()
    return capi.awesome._memory_stats()
end

return memory
