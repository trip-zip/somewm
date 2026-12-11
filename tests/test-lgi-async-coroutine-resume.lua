-- A GLib or GIO callback whose target is a yielded coroutine resumes it.
-- lgi 0.9.2 marshals the callback's arguments on that coroutine. Under LuaJIT
-- an error caught during the marshaling clears the coroutine's status, and the
-- resume then fails with "attempt to call a number value".

local runner = require("_runner")
local spawn = require("awful.spawn")
local GLib = require("lgi").GLib

local tmp_root = assert(GLib.dir_make_tmp("somewm-lgi-async-XXXXXX"))
local sub_dir = tmp_root .. "/nested"
local runtime_dir = tmp_root .. "/runtime"
local home_dir = tmp_root .. "/home"
assert(GLib.mkdir_with_parents(sub_dir, 448) == 0)
assert(GLib.mkdir_with_parents(runtime_dir, 448) == 0)
assert(GLib.mkdir_with_parents(home_dir, 448) == 0)

local function write_file(path, content)
    local f = assert(io.open(path, "w"))
    f:write(content)
    f:close()
end

write_file(tmp_root .. "/alpha.desktop",
    "[Desktop Entry]\nType=Application\nName=Alpha Test\nExec=true\n")
write_file(sub_dir .. "/beta.desktop",
    "[Desktop Entry]\nType=Application\nName=Beta Nested\nExec=true\n")
write_file(tmp_root .. "/payload.txt", "async-payload-ok")

-- The config of a second compositor. It scans a directory and reads a file at
-- load, each from a coroutine. The first Gio lookup made from a coroutine
-- after the config has loaded is lgi resolving Gio.Task while it marshals a
-- callback. The __index wrapper raises and catches an error there, which is
-- what a LuaJIT trace abort does at random on a real startup.
local cold_rc = tmp_root .. "/cold_rc.lua"
write_file(cold_rc, string.format([[
local lgi = require("lgi")
local Gio = lgi.Gio
local gears = require("gears")
local utils = require("menubar.utils")

local mt = getmetatable(Gio)
local orig_index = mt.__index
local armed = false
local tripped = false
mt.__index = function(self, sym)
    if armed and self == Gio and coroutine.running() ~= nil and not tripped then
        tripped = true
        pcall(error, "caught error during marshaling lookup")
    end
    return orig_index(self, sym)
end

local done_count = 0
local function finish()
    done_count = done_count + 1
    if done_count == 2 then
        assert(tripped, "no Gio lookup ran from a coroutine")
        io.stderr:write("COLD_OK\n")
        os.exit(0)
    end
end

utils.parse_dir(%q, function(programs)
    assert(#programs == 2, "expected 2 programs, got " .. tostring(#programs))
    finish()
end)

Gio.Async.start(function()
    local file = Gio.File.new_for_path(%q)
    local contents, err = file:async_load_contents()
    assert(contents ~= nil, "async_load_contents failed: " .. tostring(err))
    assert(tostring(contents) == "async-payload-ok")
    finish()
end)()

armed = true

gears.timer.start_new(10, function()
    io.stderr:write("COLD_TIMEOUT\n")
    os.exit(2)
end)
]], tmp_root, tmp_root .. "/payload.txt"))

local somewm_exe = assert(GLib.file_read_link("/proc/self/exe"))
local lua_search = (os.getenv("LUA_PATH") or ""):match("^([^;]+)/%?%.lua;")

local idle_ticks = 0
local idle_done = false
local idle_started = false
local cold_done
local cold_started = false

runner.run_steps({
    -- A yielded coroutine as a repeating GSourceFunc. Each yield(true) keeps
    -- the source, the final return removes it.
    function()
        if not idle_started then
            idle_started = true
            local coro = coroutine.create(function()
                coroutine.yield()
                idle_ticks = idle_ticks + 1
                coroutine.yield(true)
                idle_ticks = idle_ticks + 1
                coroutine.yield(true)
                idle_ticks = idle_ticks + 1
                idle_done = true
                return false
            end)
            assert(coroutine.resume(coro))
            GLib.idle_add(GLib.PRIORITY_DEFAULT, coro)
        end
        if idle_done then
            assert(idle_ticks == 3,
                "expected 3 coroutine idle ticks, got " .. tostring(idle_ticks))
            return true
        end
    end,

    -- The second compositor exits 0 only after both coroutines finished.
    function()
        if not cold_started then
            cold_started = true
            -- A nested run exports SOMEWM_SOCKET. A second compositor that
            -- inherits it waits about 5 s for the held path.
            local cmd = {
                "env",
                "HOME=" .. home_dir,
                "XDG_RUNTIME_DIR=" .. runtime_dir,
                "DBUS_SESSION_BUS_ADDRESS=",
                "SOMEWM_SOCKET=",
                "WLR_BACKENDS=headless",
                "WLR_RENDERER=gles2",
                "WLR_RENDERER_FORCE_SOFTWARE=1",
                "NO_AT_BRIDGE=1",
                somewm_exe,
            }
            if lua_search then
                table.insert(cmd, "-L")
                table.insert(cmd, lua_search)
            end
            table.insert(cmd, "-c")
            table.insert(cmd, cold_rc)
            spawn.easy_async(cmd, function(_, stderr, reason, code)
                cold_done = { stderr = stderr, reason = reason, code = code }
            end)
        end
        if cold_done then
            -- The second compositor leaves a shader cache under its HOME.
            os.execute("rm -rf -- '" .. tmp_root .. "'")
            assert(cold_done.reason == "exit" and cold_done.code == 0,
                "cold start failed (" .. tostring(cold_done.reason)
                .. " " .. tostring(cold_done.code) .. "):\n"
                .. tostring(cold_done.stderr))
            assert(cold_done.stderr:find("COLD_OK", 1, true),
                "missing COLD_OK marker:\n" .. tostring(cold_done.stderr))
            return true
        end
    end,
})
