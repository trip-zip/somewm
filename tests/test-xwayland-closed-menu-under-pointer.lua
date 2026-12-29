-- mouse.object_under_pointer() finds what is drawn under the pointer: an X11
-- menu while it is mapped, and nothing once the menu is closed. The X window
-- of a closed menu lives on, and its client stays in client.get().
local runner = require('_runner')
local async = require('_async')
local awful = require('awful')

if os.getenv("WLR_BACKENDS") == "headless" then
    return runner.skip("XWayland tests require visual mode (HEADLESS=0)")
end
if not os.execute("which python3 >/dev/null 2>&1") then
    return runner.skip("python3 not available for X11 helper")
end

local helper = debug.getinfo(1, "S").source:match("@(.*/)") .. "helpers/x11_override_redirect.py"

runner.run_async(function()
    local pid = awful.spawn(string.format("python3 %s closed_menu 200 200 300 200", helper))
    assert(type(pid) == "number", "spawn failed: " .. tostring(pid))
    mouse.coords({ x = 300, y = 300 })

    local menu
    assert(async.wait_for_condition(function()
        menu = client.get()[1]
        return menu and mouse.object_under_pointer() == menu
    end, 10), "the open menu is not under the pointer")

    os.execute("kill -USR1 " .. pid)
    assert(async.wait_for_condition(function()
        return mouse.object_under_pointer() == nil
    end, 5), "the closed menu is still under the pointer")

    os.execute("kill " .. pid)
    runner.done()
end)
