#!/usr/bin/env bash
#
# SomeWM must not claim org.freedesktop.Notifications when rc.lua does not
# load naughty. awful.ipc's notify command must error cleanly without loading
# naughty behind the user's back.

. "$(dirname "$0")/lib.sh"

skip_unless_bus

NOTIFY_NAME=org.freedesktop.Notifications

check_bus_not_owned_by() {
    local name="$1" busname="$2" desc="$3" owner inst
    inst=$(sw_pid "$name")
    owner=$(sw_bus_owner_pid "$busname" || true)
    if [ -z "$owner" ]; then
        pass "$desc (unowned)"
    elif [ "$owner" != "$inst" ]; then
        pass "$desc (owned by other pid $owner, not $inst)"
    else
        fail "$desc" "instance pid $inst owns $busname"
    fi
}

sw_start no-naughty --config "$ROOT_DIR/tests/rc.lua" || finish

check_eval no-naughty "naughty is not loaded by awful.ipc at startup" \
    'return tostring(package.loaded["naughty"])' nil

check_bus_not_owned_by no-naughty "$NOTIFY_NAME" \
    "instance without naughty does not own $NOTIFY_NAME"

check_eval no-naughty "IPC notify command errors when naughty is not loaded" \
    'return tostring(require("awful.ipc").dispatch("notify hi"):match("^ERROR"))' \
    'ERROR'

check_eval no-naughty "naughty stays unloaded after IPC notify error" \
    'return tostring(package.loaded["naughty"])' nil

check_bus_not_owned_by no-naughty "$NOTIFY_NAME" \
    "instance still does not own $NOTIFY_NAME after IPC notify"

sw_reload no-naughty || finish

check_eval no-naughty "naughty stays unloaded after hot-reload" \
    'return tostring(package.loaded["naughty"])' nil

check_bus_not_owned_by no-naughty "$NOTIFY_NAME" \
    "instance does not own $NOTIFY_NAME after hot-reload"

sw_check_log_clean no-naughty

finish
