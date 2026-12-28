-- tests/rc.lua plus naughty with the D-Bus daemon disabled during startup.

dofile(assert(os.getenv("SOMEWM_TEST_BASE_RC"),
    "SOMEWM_TEST_BASE_RC must point at the base config to load"))

local naughty = require("naughty")
naughty.dbus.enabled = false

NOTIF_COUNT = 0
NOTIF_LAST = ""

naughty.connect_signal("request::display", function(n)
    NOTIF_COUNT = NOTIF_COUNT + 1
    NOTIF_LAST = n.title or ""
end)

-- vim: filetype=lua:expandtab:shiftwidth=4:tabstop=8:softtabstop=4:textwidth=80
