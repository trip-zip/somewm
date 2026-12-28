#!/usr/bin/env bash
#
# SomeWM must not claim org.freedesktop.Notifications when naughty is not
# loaded, or when rc.lua sets naughty.dbus.enabled = false. Toggling
# naughty.dbus.enabled at runtime must cleanly acquire and release the name.

. "$(dirname "$0")/lib.sh"

skip_unless_bus

NOTIFY_NAME=org.freedesktop.Notifications
NOTIFY_PATH=/org/freedesktop/Notifications

# Verify nobody on this private bus owns the name for our instance.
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

# --- Part 1: config that does not require("naughty") ------------------------

sw_start no-naughty --config "$ROOT_DIR/tests/rc.lua" || finish

check_eval no-naughty "naughty is not loaded by awful.ipc at startup" \
    'return tostring(package.loaded["naughty"])' nil

check_bus_not_owned_by no-naughty "$NOTIFY_NAME" \
    "instance without naughty does not own $NOTIFY_NAME"

# Invoking the IPC notify command must error cleanly without loading naughty.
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
sw_stop no-naughty

# --- Part 2: config with naughty loaded and naughty.dbus.enabled = false ----

sw_start opt-out --config "$RESTART_DIR/configs/rc-naughty-no-dbus.lua" || finish

check_eval opt-out "naughty.dbus.enabled is false and owned is false" \
    'local nd = require("naughty").dbus; return tostring(nd.enabled) .. "/" .. tostring(nd.owned)' \
    'false/false'

check_bus_not_owned_by opt-out "$NOTIFY_NAME" \
    "instance with naughty.dbus.enabled=false does not own $NOTIFY_NAME"

# Local naughty notifications and IPC notify still work without D-Bus.
check_eval opt-out "local naughty.notification still works" \
    'require("naughty").notification({ title = "local" }); return tostring(NOTIF_COUNT) .. "/" .. NOTIF_LAST' \
    '1/local'

check_eval opt-out "IPC notify succeeds when naughty is loaded" \
    'return require("awful.ipc").dispatch("notify --title from-ipc body"):match("^[^\n]+")' \
    'OK'
check_eval opt-out "IPC notify delivered to request::display" \
    'return tostring(NOTIF_COUNT) .. "/" .. NOTIF_LAST' \
    '2/from-ipc'

# Runtime toggle ON: acquires org.freedesktop.Notifications and serves Notify.
sw_eval opt-out 'require("naughty").dbus.enabled = true; return "ok"' \
    || fail "could not enable naughty.dbus at runtime" "$EVAL_ERROR"

sw_wait_true opt-out 'return tostring(require("naughty").dbus.owned)' 5 \
    && pass "naughty.dbus.owned becomes true after enabling at runtime" \
    || fail "naughty.dbus.owned did not become true after enabling at runtime"

check_bus_owner opt-out "$NOTIFY_NAME" \
    "instance owns $NOTIFY_NAME after runtime enable"

sw_bus_call "$NOTIFY_NAME" "$NOTIFY_PATH" "$NOTIFY_NAME.Notify" \
    somewm-test 0 "" from-dbus body "[]" "{}" 2000
check_match "D-Bus Notify returns an id after runtime enable" "$BUS_OUT" '^\(uint32 [0-9]+,\)$'
check_eval opt-out "D-Bus Notify reached this compositor" \
    'return tostring(NOTIF_COUNT) .. "/" .. NOTIF_LAST' \
    '3/from-dbus'

# Runtime toggle OFF: releases org.freedesktop.Notifications.
check_eval opt-out "naughty.dbus.owned is false immediately after runtime disable" \
    'local nd = require("naughty").dbus; nd.enabled = false; return tostring(nd.owned)' \
    'false'

# Give dbus-daemon a moment to process ReleaseName before checking ownership.
inst=$(sw_pid opt-out)
deadline=$((SECONDS + 5))
released=0
while [ "$SECONDS" -lt "$deadline" ]; do
    owner=$(sw_bus_owner_pid "$NOTIFY_NAME" || true)
    if [ "$owner" != "$inst" ]; then
        released=1
        break
    fi
    sleep 0.1
done
check "instance released $NOTIFY_NAME after runtime disable" "$released" "1"

# Hot-reload reapplies rc.lua's naughty.dbus.enabled = false.
sw_reload opt-out || finish

check_eval opt-out "naughty.dbus.enabled stays false after hot-reload" \
    'local nd = require("naughty").dbus; return tostring(nd.enabled) .. "/" .. tostring(nd.owned)' \
    'false/false'

check_bus_not_owned_by opt-out "$NOTIFY_NAME" \
    "instance does not own $NOTIFY_NAME after hot-reload"

sw_check_log_clean opt-out

finish
