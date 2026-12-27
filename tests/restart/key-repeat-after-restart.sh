#!/usr/bin/env bash
#
# Holding a reload keybinding past keyboard_repeat_delay must hot-reload once.
#
# keypress() arms group->key_repeat_source on the Wayland event loop after
# keybinding() queues awesome.restart(). Without cancelling active key repeat
# on hot-reload, the timer keeps firing into the rebuilt Lua state and chains
# back-to-back reloads until the key is released.

. "$(dirname "$0")/lib.sh"

sw_require_helper test-virtual-keyboard-client

sw_start hr-kr --config "$RESTART_DIR/configs/rc-key-repeat.lua" || finish

# Hold Mod4+Control+r past the 150 ms repeat_delay (50 Hz rate).
sw_spawn hr-kr "$SW_HELPER --hold-ms 600 Mod4+Control r" || finish

# Wait for the reload, then past the hold window so any surviving repeat timer fires.
deadline=$((SECONDS + 10))
while [ "$(log_count hr-kr "hot-reload: complete")" -lt 1 ] && [ "$SECONDS" -lt "$deadline" ]; do
    sleep 0.05
done
sleep 0.8

check_eval hr-kr "reloaded state answers IPC with awesome._restart = true" \
    'return tostring(awesome._restart)' true
check_log_count hr-kr "held reload shortcut triggered exactly one hot-reload" \
    "hot-reload: complete" 1

sw_spawn hr-kr "$SW_HELPER --hold-ms 350 Mod4 F10" || finish
check_wait_true hr-kr "normal key repeat still fires after hot-reload" \
    'return tostring(REPEAT_HITS >= 2)' 5

sw_check_log_clean hr-kr

finish
