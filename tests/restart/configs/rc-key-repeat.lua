-- tests/rc.lua with fast key repeat, Mod4+Control+r bound to awesome.restart(),
-- and Mod4+F10 counting repeats to verify key repeat survives hot-reload.

dofile(assert(os.getenv("SOMEWM_TEST_BASE_RC"),
    "SOMEWM_TEST_BASE_RC must point at the base config to load"))

local awful = require("awful")

awful.input.keyboard_repeat_delay = 150
awful.input.keyboard_repeat_rate = 50

REPEAT_HITS = 0

awful.keyboard.append_global_keybindings({
    awful.key({ "Mod4", "Control" }, "r", awesome.restart),
    awful.key({ "Mod4" }, "F10", function()
        REPEAT_HITS = REPEAT_HITS + 1
    end),
})
