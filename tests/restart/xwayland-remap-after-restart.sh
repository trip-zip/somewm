#!/usr/bin/env bash
# A withdrawn X11 window retains its wlroots listeners until it maps again
# or is destroyed. Reload while it is absent from client.get().
. "$(dirname "$0")/lib.sh"

command -v Xwayland >/dev/null || skip "Xwayland is unavailable"
command -v xdotool >/dev/null || skip "xdotool is unavailable"
sw_require_helper test-x11-grab-client

sw_start hr-x11-remap --config "$ROOT_DIR/tests/rc.lua" || finish
sw_eval hr-x11-remap 'return os.getenv("DISPLAY") or ""' || finish
[ -n "$EVAL_VALUE" ] || skip "the test compositor has no XWayland display"
export DISPLAY="$EVAL_VALUE"

sw_spawn hr-x11-remap "$SW_HELPER $XDG_RUNTIME_DIR/x11-remap.events restart_remap 40 40 200 150 no-grab" || finish
check_client_appeared hr-x11-remap restart_remap || finish

sw_eval hr-x11-remap 'for _, c in ipairs(client.get()) do if c.class == "restart_remap" then return c.window end end' || finish
window="$EVAL_VALUE"

xdotool windowunmap "$window" || {
    fail "withdrew the test X11 window"
    finish
}
no_client='for _, c in ipairs(client.get()) do if c.class == "restart_remap" then return false end end; return true'
check_wait_true hr-x11-remap "withdrawn window left client.get()" "$no_client" 5 || finish

sw_reload hr-x11-remap || finish
check_eval hr-x11-remap "withdrawn window stayed hidden after reload" "$no_client" true

xdotool windowmap "$window" || {
    fail "remapped the test X11 window"
    finish
}
check_client_appeared hr-x11-remap restart_remap || finish
check_eval hr-x11-remap "the same X11 window remapped once" \
    "local n = 0; for _, c in ipairs(client.get()) do if c.window == $window then n = n + 1 end end; return n" 1
sw_check_log_clean hr-x11-remap "post-remap log"

finish
