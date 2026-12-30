-- Verifies tag.screen IPC/Lua moves, cross-screen swap, and delete keep
-- awful.tag's screen property and C _screen synced, emit once, and preserve tag.index.

local runner = require("_runner")
local async = require("_async")
local utils = require("_utils")
local awful = require("awful")
local gtable = require("gears.table")

local client_bin = assert(utils.binary_or_skip("./build-test/test-transient-client"))

local function assert_tag_screen(t, expected, label)
    assert(t.screen == expected,
        string.format("%s: t.screen mismatch (%s ~= %s)", label, tostring(t.screen), tostring(expected)))
    assert(awful.tag.getproperty(t, "screen") == expected,
        string.format("%s: awful.tag screen property mismatch", label))
    assert(t._screen == expected,
        string.format("%s: C _screen backing pointer mismatch", label))
end

runner.run_async(function()
    local s1 = screen[1]
    local s2 = screen.fake_add(2000, 0, 800, 600)
    assert(s1 and s2 and screen.count() >= 2, "expected two screens after fake_add")

    local t_keep = awful.tag.add("ipc-keep", { screen = s1 })
    local t_a = awful.tag.add("ipc-a", { screen = s1 })
    local t_b = awful.tag.add("ipc-b", { screen = s2 })

    assert_tag_screen(t_a, s1, "initial ipc-a")
    assert_tag_screen(t_b, s2, "initial ipc-b")

    local screen_signals = 0
    t_a:connect_signal("property::screen", function()
        screen_signals = screen_signals + 1
    end)

    awful.screen.focus(s1)
    assert(awful.screen.focused() == s1, "screen 1 should be focused before IPC tag screen")
    local done, output, errors, code
    awful.spawn.easy_async({
        os.getenv("SOMEWM_CLIENT") or "./build-test/somewm-client",
        "tag", "screen", "ipc-a", tostring(s2.index),
    }, function(stdout, stderr, _, exit)
        output, errors, code, done = stdout, stderr, exit, true
    end)
    assert(async.wait_for_condition(function() return done end, 5, 0.01),
        "IPC command did not finish")
    local reply = output .. errors
    assert(code == 0 and not reply:lower():find("error", 1, true), reply)
    assert(output:find(string.format("Moved tag 'ipc-a' to screen %d", s2.index), 1, true), reply)

    assert_tag_screen(t_a, s2, "after IPC move")
    assert(screen_signals == 1,
        string.format("expected 1 property::screen signal after IPC move, got %d", screen_signals))
    assert(t_a.index >= 1 and t_a.index <= #s2.tags, "t_a.index should be valid on destination screen")

    awful.tag.object.set_index(t_a, 1)
    assert(t_a.index == 1 and s2.tags[1] == t_a, "set_index(1) should place ipc-a first on s2")
    t_a.index = 2
    assert(t_a.index == 2 and s2.tags[2] == t_a, "t.index = 2 should place ipc-a second on s2")
    t_a.index = 1
    assert(t_a.index == 1 and s2.tags[1] == t_a, "t.index = 1 should place ipc-a first on s2")

    awful.spawn({ client_bin, "tag_screen_client" })
    local spawned = assert(async.wait_for_client("tag_screen_client", 5), "test client did not appear")
    spawned:move_to_tag(t_a)
    assert(spawned.screen == s2, "client should start on s2")

    t_a.screen = s1
    assert_tag_screen(t_a, s1, "after direct Lua move")
    assert(screen_signals == 2,
        string.format("expected 2 property::screen signals after direct move, got %d", screen_signals))
    assert(spawned.screen == s1, "client should move to s1 with its tag")
    t_a.index = 1
    assert(t_a.index == 1 and s1.tags[1] == t_a, "t.index = 1 should work after direct move")

    t_a:swap(t_b)
    assert_tag_screen(t_a, s2, "ipc-a after swap")
    assert_tag_screen(t_b, s1, "ipc-b after swap")
    assert(gtable.hasitem(s2.tags, t_a), "s2.tags should contain ipc-a after swap")
    assert(gtable.hasitem(s1.tags, t_b), "s1.tags should contain ipc-b after swap")

    spawned:kill()
    assert(async.wait_for_no_clients(5), "test client did not exit")

    t_a:delete()
    assert_tag_screen(t_a, nil, "after delete")

    t_b:delete()
    t_keep:delete()
    s2:fake_remove()

    runner.done()
end)
