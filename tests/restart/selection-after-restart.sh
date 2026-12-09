#!/usr/bin/env bash
#
# A hot-reload must not leave selection listeners pointed at the destroyed state.
#
# selection.watcher embeds its two wl_listeners in the userdata and links
# them into the seat. selection.acquire embeds a destroy listener in the
# userdata, and the seat keeps its data source alive. A listener left linked
# dispatches every later clipboard change into an object of a state that is
# gone.
#
# The config's selection_changed handler counts calls in a global. Before the
# reload one acquire counts 1. After it the rebuilt state's counter must also
# read 1 after one acquire, and no signal may reach a non-object.
#
# The handler also logs each call. The reload clears the seat's selection while
# the old state is still open, so an old watcher left linked runs its handler
# then: a third line. The collector unlinks it at lua_close either way, so the
# counter alone does not see it.

. "$(dirname "$0")/lib.sh"

CALLED="rc-selection: selection_changed"
CHANGED="'selection_changed' on non-object"
RELEASED="'release' on non-object"

# The acquire calls wlr_seat_set_selection inside the Lua chunk, and wlroots
# emits set_selection from there, so the counter is current when the eval
# replies.
PROBE='ACQ = selection.acquire{selection = "CLIPBOARD", mime_types = {"text/plain"}}; return tostring(SEL_WATCHER.active) .. "|" .. tostring(ACQ.active) .. "|" .. SEL_CHANGES'

sw_start hr-sel --config "$RESTART_DIR/configs/rc-selection.lua" || finish

check_eval hr-sel "the watcher hears the config acquire the clipboard once" \
    "$PROBE" "true|true|1"

sw_reload hr-sel || finish

check_eval hr-sel "the rebuilt state's watcher hears one acquire once" \
    "$PROBE" "true|true|1"

check_log_count hr-sel "the old state's handler did not run during the reload" \
    "$CALLED" 2
check_log_count hr-sel "no selection_changed reached a non-object" \
    "$CHANGED" 0
check_log_count hr-sel "no release reached a non-object" \
    "$RELEASED" 0

sw_check_log_clean hr-sel "post-reload log"

finish
