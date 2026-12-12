#!/usr/bin/env bash
#
# Hot-reloading while a client close exit is active must release the kept
# exit frame cleanly, leave no exiting subtree after the reload, and keep
# the compositor responsive with a clean log.

. "$(dirname "$0")/lib.sh"

CLIENT_BIN="$ROOT_DIR/build-test/test-transient-client"
[ -x "$CLIENT_BIN" ] || skip "test-transient-client not built"

sw_start hr-close-exit --config "$ROOT_DIR/tests/rc.lua" || finish

REPORT=$(mktemp)
trap 'rm -f "$REPORT"' EXIT

sw_eval hr-close-exit \
    "local awful = require('awful'); awful.spawn({'$CLIENT_BIN', 'HR_CLOSE_EXIT', '$REPORT', '0', 'ffe0e0e0', '0'}); return 'ok'" \
    || { fail "spawned close-exit client" "$EVAL_ERROR"; finish; }

check_client_appeared hr-close-exit HR_CLOSE_EXIT || finish

sw_eval hr-close-exit \
    "for _, c in ipairs(client.get()) do if c.class == 'HR_CLOSE_EXIT' then c.floating = true; c.border_width = 0; c.shadow = true; c:geometry{x = 200, y = 120, width = 200, height = 140}; c.animation = {duration = 2, easing = 'linear', disappear = {opacity = 0}} end end; return 'ok'" \
    || { fail "configured close-exit client" "$EVAL_ERROR"; finish; }

sleep 0.2

sw_eval hr-close-exit \
    "for _, c in ipairs(client.get()) do if c.class == 'HR_CLOSE_EXIT' then c:kill() end end; return 'ok'" \
    || { fail "killed close-exit client" "$EVAL_ERROR"; finish; }

sleep 0.5

sw_eval hr-close-exit 'return awesome._clay_tree(screen[1])' \
    || { fail "read tree dump before reload" "$EVAL_ERROR"; finish; }
check_match "exiting line present before reload" "$EVAL_VALUE" '(^|[[:cntrl:]])  - w=fixed\(200\)'
check_match "fade overlay present before reload" "$EVAL_VALUE" 'FADE_START'

sw_reload hr-close-exit || finish

check_eval hr-close-exit "compositor answers after reload" 'return 1 + 1' 2
sw_eval hr-close-exit 'return awesome._clay_tree(screen[1])' \
    || { fail "read tree dump after reload" "$EVAL_ERROR"; finish; }
if printf '%s\n' "$EVAL_VALUE" | grep -qE '^  - '; then
    fail "dump holds no exiting line after reload" "$EVAL_VALUE"
else
    pass "dump holds no exiting line after reload"
fi
if printf '%s\n' "$EVAL_VALUE" | grep -qF 'FADE_START'; then
    fail "dump holds no overlay after reload" "$EVAL_VALUE"
else
    pass "dump holds no overlay after reload"
fi

sw_check_log_clean hr-close-exit "post-reload log"

if grep -qE "AddressSanitizer|UndefinedBehaviorSanitizer|LeakSanitizer|runtime error:" "$(sw_log hr-close-exit)" 2>/dev/null; then
    fail "instance log has no sanitizer lines" \
        "$(grep -E "AddressSanitizer|UndefinedBehaviorSanitizer|LeakSanitizer|runtime error:" "$(sw_log hr-close-exit)" | head -5)"
else
    pass "instance log has no sanitizer lines"
fi

finish
