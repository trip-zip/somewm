#!/bin/sh
# somewm session wrapper with systemd integration
#
# Launch somewm as a systemd user service with proper session lifecycle.
# Display managers should use this as their Exec entry.

# Source environment.d configs for TTY parity with display manager sessions
for _conf in "$HOME/.config/environment.d/"*.conf; do
    [ -f "$_conf" ] || continue
    set -a
    . "$_conf"
    set +a
done
unset _conf

# If we're already being run as a systemd service, just exec the compositor
if [ -n "${MANAGERPID:-}" ] && [ "${SYSTEMD_EXEC_PID:-}" = "$$" ]; then
    case "$(ps -p "$MANAGERPID" -o cmd=)" in
    *systemd*--user*)
        exec somewm
        ;;
    esac
fi

# Make sure systemd is available
if ! hash systemctl >/dev/null 2>&1; then
    echo "systemd not found. Run somewm directly instead." >&2
    exit 1
fi

# Stop the graphical session services and remove the compositor's variables
# from the user manager. somewm.service inherits them, and a WAYLAND_DISPLAY
# left there makes the next somewm look for a parent compositor.
end_session() {
    systemctl --user start --job-mode=replace-irreversibly somewm-shutdown.target
    systemctl --user unset-environment \
        WAYLAND_DISPLAY \
        DISPLAY \
        XDG_SESSION_TYPE \
        XDG_CURRENT_DESKTOP
}

# Print the logind state of session $1.
session_state() {
    loginctl show-session "$1" -p State --value 2>/dev/null
}

# somewm.service runs outside the login session, so it outlives a session
# that ends before this script reaches end_session. An empty State counts
# as gone only when logind answers for this session, since logind prints
# nothing when it is unreachable too.
if systemctl --user -q is-active somewm.service; then
    old=$(systemctl --user show-environment | sed -n 's/^XDG_SESSION_ID=//p')
    state=active
    if [ -n "$old" ] && [ -n "${XDG_SESSION_ID:-}" ] &&
        [ "$old" != "$XDG_SESSION_ID" ] &&
        [ -n "$(session_state "$XDG_SESSION_ID")" ]; then
        state=$(session_state "$old")
    fi
    case "$state" in
    "" | closing) ;;
    *)
        echo "A somewm session is already running." >&2
        exit 1
        ;;
    esac
    echo "Stopping somewm left over from session $old." >&2
    systemctl --user stop somewm.service
    end_session
fi

# Reset failed state of all user units
systemctl --user reset-failed

# Import session-relevant variables into systemd user manager
systemctl --user import-environment \
    DBUS_SESSION_BUS_ADDRESS \
    HOME \
    LANG \
    PATH \
    SHELL \
    SSH_AUTH_SOCK \
    XDG_RUNTIME_DIR \
    XDG_SEAT \
    XDG_SESSION_ID \
    XDG_VTNR

# Set compositor-specific variables
systemctl --user set-environment \
    XDG_CURRENT_DESKTOP=somewm \
    XDG_SESSION_TYPE=wayland

# D-Bus activation environment is independent from systemd
if hash dbus-update-activation-environment 2>/dev/null; then
    dbus-update-activation-environment --all
fi

# Start somewm and block until it exits
rc=0
systemctl --user --wait start somewm.service || rc=$?

end_session
exit "$rc"

# The compositor owns its sockets and removes them on shutdown. Other
# Wayland sessions may share XDG_RUNTIME_DIR, so do not remove their sockets.
