#!/usr/bin/env bash
# A withdrawn X11 window retains its wlroots listeners until it maps again
# or is destroyed. Reload while it is absent from client.get().
. "$(dirname "$0")/lib.sh"

command -v Xwayland >/dev/null || skip "Xwayland is unavailable"
command -v python3 >/dev/null || skip "python3 is unavailable"
helper="$ROOT_DIR/tests/helpers/x11_unmap_remap.py"
[ -f "$helper" ] || skip "x11_unmap_remap.py is unavailable"

sw_start hr-x11-remap --config "$ROOT_DIR/tests/rc.lua" || finish
sw_eval hr-x11-remap 'return os.getenv("DISPLAY") or ""' || finish
[ -n "$EVAL_VALUE" ] || skip "the test compositor has no XWayland display"

sw_spawn hr-x11-remap "python3 $helper restart_remap" || finish
client_pid="$SPAWN_PID"
_bg_pids="$_bg_pids $client_pid"
check_client_appeared hr-x11-remap restart_remap || finish

sw_eval hr-x11-remap 'for _, c in ipairs(client.get()) do if c.class == "restart_remap" then return c.window end end' || finish
window="$EVAL_VALUE"

kill -USR1 "$client_pid" || {
    fail "withdrew the test X11 window"
    finish
}
no_client='for _, c in ipairs(client.get()) do if c.class == "restart_remap" then return false end end; return true'
check_wait_true hr-x11-remap "withdrawn window left client.get()" "$no_client" 5 || finish

sw_reload hr-x11-remap || finish
check_eval hr-x11-remap "withdrawn window stayed hidden after reload" "$no_client" true

kill -USR2 "$client_pid" || {
    fail "remapped the test X11 window"
    finish
}
check_client_appeared hr-x11-remap restart_remap || finish
check_eval hr-x11-remap "the same X11 window remapped once" \
    "local n = 0; for _, c in ipairs(client.get()) do if c.window == $window then n = n + 1 end end; return n" 1
sw_check_log_clean hr-x11-remap "post-remap log"

finish
