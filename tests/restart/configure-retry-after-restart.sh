#!/usr/bin/env bash
#
# A client with an armed configure retry timer must survive a hot reload.
# Before the reload detaches the client, the timer's callback data points at
# the Lua userdata that lua_close() frees. If the timer is not removed before
# the snapshot copy, the next retry fires on freed memory.

. "$(dirname "$0")/lib.sh"

sw_require_helper test-transient-client
CLIENT=$SW_HELPER

sw_start hr-retry --config "$ROOT_DIR/tests/rc.lua" || finish

sw_eval hr-retry 'local awful = require("awful"); screen[1].selected_tag.layout = awful.layout.suit.tile; return "ok"'
check "tiled layout set" "$EVAL_VALUE" "ok"

# Answer the first three new-size configures at the old 200x200 size so the
# compositor arms the configure retry timer before the reload.
sw_spawn hr-retry "$CLIENT ignores_configure /dev/null 0 ff204060 0 0 0 0 3" || finish
check_client_appeared hr-retry ignores_configure || finish

sleep 0.2
sw_reload hr-retry || finish

# Wait past the 1s retry interval so an uncancelled timer from before the
# reload would fire against the freed userdata.
sleep 1.5

check_eval hr-retry "compositor survived and kept the client" \
    'local cs = client.get(); return tostring(#cs) .. ":" .. tostring(cs[1] and cs[1].valid)' \
    "1:true"

# Trigger another tiled configure after the reload so a fresh retry timer is
# armed and fired on the restored client userdata.
sw_eval hr-retry 'local awful = require("awful"); screen[1].selected_tag.layout = awful.layout.suit.tile; return "ok"'
sleep 1.5

check_eval hr-retry "restored client survived post-reload retry" \
    'local cs = client.get(); return tostring(#cs) .. ":" .. tostring(cs[1] and cs[1].valid)' \
    "1:true"

sw_check_log_clean hr-retry "post-reload log"

finish
