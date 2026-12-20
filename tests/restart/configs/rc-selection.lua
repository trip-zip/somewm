-- tests/rc.lua plus a clipboard watcher that counts selection_changed, for the
-- selection restart test. Each call also writes a line to the log, so a call
-- into the old state during the reload is visible after that state is gone.

dofile(assert(os.getenv("SOMEWM_TEST_BASE_RC"),
    "SOMEWM_TEST_BASE_RC must point at the base config to load"))

SEL_CHANGES = 0
SEL_WATCHER = selection.watcher("CLIPBOARD")
SEL_WATCHER:connect_signal("selection_changed", function()
    SEL_CHANGES = SEL_CHANGES + 1
    io.stderr:write("rc-selection: selection_changed\n")
end)
SEL_WATCHER.active = true

-- vim: filetype=lua:expandtab:shiftwidth=4:tabstop=8:softtabstop=4:textwidth=80
