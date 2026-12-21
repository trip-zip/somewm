#!/usr/bin/env bash
#
# Process-level test: somewm must exit without dying to a signal when
# XWayland fails to start.
#
# Starts a headless somewm inside a private mount namespace where the
# Xwayland binary is masked with /dev/null so wlr_xwayland_create() returns
# NULL. Sends SIGTERM once the IPC socket is up and checks that somewm exits
# cleanly (exit status below 128) within the timeout.
#
# Usage: ./tests/test-exit-without-xwayland.sh [path-to-somewm-binary]

set -u

SOMEWM_ARG="${1:-./build-test/somewm}"

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"

if [ ! -x "$SOMEWM_ARG" ]; then
    echo "Error: somewm binary not found at $SOMEWM_ARG" >&2
    echo "Run 'make build-test' first" >&2
    exit 1
fi
# Resolve to an absolute path so we can spawn it after isolating the environment.
SOMEWM="$(cd "$(dirname "$SOMEWM_ARG")" && pwd)/$(basename "$SOMEWM_ARG")"

XWAYLAND_BIN="$(pkg-config --variable=xwayland xwayland 2>/dev/null || true)"
if [ -z "$XWAYLAND_BIN" ] || [ ! -x "$XWAYLAND_BIN" ]; then
    XWAYLAND_BIN="$(command -v Xwayland 2>/dev/null || true)"
fi
if [ -z "$XWAYLAND_BIN" ] || [ ! -x "$XWAYLAND_BIN" ]; then
    echo "SKIP: no Xwayland binary to hide"
    exit 0
fi

if ! unshare -r -m true 2>/dev/null; then
    echo "SKIP: unprivileged user namespaces are not available"
    exit 0
fi

START_TIMEOUT=15   # seconds to wait for the compositor to come up
TERM_TIMEOUT=5     # seconds SIGTERM has to work before we force-kill

# Isolated, headless environment so the test never touches a real session.
TMP_DIR="$(mktemp -d)"
RUNTIME_DIR="$TMP_DIR/runtime"
mkdir -p "$RUNTIME_DIR"
chmod 700 "$RUNTIME_DIR"
CONFIG_DIR="$TMP_DIR/config/somewm"
mkdir -p "$CONFIG_DIR"
cp "$ROOT_DIR/tests/rc.lua" "$CONFIG_DIR/rc.lua"

export WLR_BACKENDS=headless
export WLR_WL_OUTPUTS=1
export NO_AT_BRIDGE=1
export XDG_RUNTIME_DIR="$RUNTIME_DIR"
export XDG_CONFIG_HOME="$TMP_DIR/config"
export LUA_PATH="$ROOT_DIR/lua/?.lua;$ROOT_DIR/lua/?/init.lua;$ROOT_DIR/tests/?.lua;;"
# Force the headless backend and clear WLR_XWAYLAND so wlroots checks the
# compiled-in Xwayland path that is masked below.
unset DISPLAY WAYLAND_DISPLAY SOMEWM_SOCKET WLR_XWAYLAND

SOCKET="$XDG_RUNTIME_DIR/somewm-socket"
LOG="$TMP_DIR/somewm.log"

SOMEWM_PID=""
cleanup() {
    [ -n "$SOMEWM_PID" ] && kill -KILL "$SOMEWM_PID" 2>/dev/null
    rm -rf "$TMP_DIR" 2>/dev/null
    return 0
}
trap cleanup EXIT INT TERM

fail() {
    echo "--- FAIL: $1"
    echo "Last 30 lines of somewm log:"
    tail -30 "$LOG" 2>/dev/null | sed 's/^/    /'
    exit 1
}

# Start the compositor in a private mount namespace where Xwayland is masked
# with /dev/null. Both unshare and sh exec, so $! is somewm itself.
unshare -r -m sh -c 'mount --bind /dev/null "$1" && exec "$2"' sh "$XWAYLAND_BIN" "$SOMEWM" >"$LOG" 2>&1 &
SOMEWM_PID=$!

# Wait for startup: the IPC socket appears once the main loop is serving.
count=0
max=$(( START_TIMEOUT * 10 ))
while [ ! -S "$SOCKET" ] && [ "$count" -lt "$max" ]; do
    if ! kill -0 "$SOMEWM_PID" 2>/dev/null; then
        fail "somewm exited during startup"
    fi
    sleep 0.1
    count=$(( count + 1 ))
done
[ -S "$SOCKET" ] || fail "timed out waiting for somewm to start (${START_TIMEOUT}s)"

if ! grep -q "failed to setup XWayland X server, continuing without it" "$LOG"; then
    kill -TERM "$SOMEWM_PID" 2>/dev/null || true
    wait "$SOMEWM_PID" 2>/dev/null || true
    SOMEWM_PID=""
    echo "SKIP: could not make XWayland fail to start"
    exit 0
fi

echo "--- INFO: somewm up without XWayland (pid $SOMEWM_PID); sending SIGTERM"

# The assertion: SIGTERM must terminate cleanly without a fatal signal.
kill -TERM "$SOMEWM_PID"

# Watchdog: if SIGTERM is ignored, force-kill after the timeout and leave a marker.
( sleep "$TERM_TIMEOUT"; touch "$TMP_DIR/forced"; kill -KILL "$SOMEWM_PID" 2>/dev/null ) &
WATCHDOG_PID=$!

# Block until somewm exits (via SIGTERM, a crash signal, or the watchdog's SIGKILL).
STATUS=0
wait "$SOMEWM_PID" 2>/dev/null || STATUS=$?

# Stop the watchdog if it is still sleeping.
kill "$WATCHDOG_PID" 2>/dev/null || true
wait "$WATCHDOG_PID" 2>/dev/null || true

SOMEWM_PID=""   # reaped above; don't let cleanup() kill a recycled pid

if [ -f "$TMP_DIR/forced" ]; then
    fail "SIGTERM ignored: somewm did not exit within ${TERM_TIMEOUT}s (needed SIGKILL)"
fi

if [ "$STATUS" -ge 128 ]; then
    SIG=$(( STATUS - 128 ))
    fail "somewm exited on signal $SIG (exit status $STATUS)"
fi

echo "--- PASS: somewm exited cleanly without XWayland (exit status $STATUS)"
echo "PASS"
exit 0
