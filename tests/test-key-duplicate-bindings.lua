---------------------------------------------------------------------------
--- Every key binding that matches one key event runs, the most recently
--- added first, for global and client bindings. A press handler that
--- removes another matched binding does not stop that binding's press,
--- only its later events. Issue 751.
---------------------------------------------------------------------------
-- luacheck: globals awesome client

local runner = require("_runner")
local async = require("_async")
local awful = require("awful")
local utils = require("_utils")

local KEYBOARD = utils.binary_or_skip("./build-test/test-virtual-keyboard-client")
if not KEYBOARD then return runner.skip("test helper not built") end
local CLIENT = utils.binary_or_skip("./build-test/test-content-pattern-client")
if not CLIENT then return runner.skip("test helper not built") end

runner.run_async(function()
    local seen, args = {}, {}

    -- Global handlers get no argument, so they add nothing to args.
    local function record(name)
        local function on(event)
            return function(arg)
                table.insert(seen, name .. " " .. event)
                args[#args + 1] = arg
            end
        end
        return on("press"), on("release")
    end

    local function expect(want, what)
        local got, wanted = table.concat(seen, ", "), table.concat(want, ", ")
        assert(got == wanted, what .. ": expected " .. wanted .. ", got " .. got)
    end

    -- Returns after the client exits. Its closing roundtrip means the
    -- compositor has run keybinding() for every event it sent.
    local function press(modifier, keysym)
        local result
        awful.spawn.easy_async({ KEYBOARD, modifier, keysym }, function(_, stderr, _, code)
            result = { code = code, stderr = stderr }
        end)
        assert(async.wait_for_condition(function() return result end, 5, 0.01),
            "virtual keyboard client did not exit")
        assert(result.code == 0, "virtual keyboard client failed: " .. result.stderr)
    end

    -- Case 1: two global keys on one combo.
    local a = awful.key({ "Mod4" }, "F6", record("A"))
    local b = awful.key({ "Mod4" }, "F6", record("B"))
    awful.keyboard.append_global_keybindings({ a, b })
    press("Mod4", "F6")
    expect({ "B press", "A press", "B release", "A release" },
        "two global keys on Mod4+F6")

    -- Case 2: D's press handler removes C. C was collected before any
    -- handler ran, so it still gets this press, and nothing after it.
    seen = {}
    local c_key = awful.key({ "Mod4" }, "F7", record("C"))
    local d_press, d_release = record("D")
    local d_key = awful.key({ "Mod4" }, "F7", function()
        d_press()
        awful.keyboard.remove_global_keybinding(c_key)
    end, d_release)
    awful.keyboard.append_global_keybindings({ c_key, d_key })
    press("Mod4", "F7")
    expect({ "D press", "C press", "D release" },
        "first Mod4+F7, D removes C on press")
    press("Mod4", "F7")
    expect({ "D press", "C press", "D release", "D press", "D release" },
        "second Mod4+F7, after C was removed")

    -- Case 3: two client keys on one combo, with the focused client as
    -- the handlers' argument.
    seen = {}
    local pid = awful.spawn({ CLIENT })
    assert(type(pid) == "number", "spawn failed: " .. tostring(pid))
    local c = async.wait_for_client("content_pattern_test", 5)
    assert(c, "content_pattern_test client did not appear")
    client.focus = c
    assert(async.wait_for_focus("content_pattern_test", 5) == c,
        "content_pattern_test client did not get focus, client.focus is "
        .. tostring(client.focus))

    c:append_keybinding(awful.key({ "Mod4" }, "F8", record("E")))
    c:append_keybinding(awful.key({ "Mod4" }, "F8", record("F")))
    press("Mod4", "F8")
    expect({ "F press", "E press", "F release", "E release" },
        "two client keys on Mod4+F8")
    assert(#args == 4, "key handlers stored " .. #args
        .. " arguments, expected 4")
    for i, arg in ipairs(args) do
        assert(arg == c, "client key handler " .. i .. " got "
            .. tostring(arg) .. ", not the focused client")
    end

    awesome.kill(pid, 15)
    assert(async.wait_for_condition(function() return not c.valid end, 5, 0.01),
        "content_pattern_test client did not exit")
    os.remove("/tmp/test-content-pattern-" .. pid .. ".scale")
    os.remove("/tmp/test-content-pattern-" .. pid .. ".fractional")
    for _, key in ipairs({ a, b, d_key }) do
        awful.keyboard.remove_global_keybinding(key)
    end
    runner.done()
end)
