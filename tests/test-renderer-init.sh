#!/usr/bin/env bash
#
# Startup tests for GLES2 renderer initialization, WLR_RENDERER overrides,
# strict WLR_RENDER_DRM_DEVICE handling, missing EGL failure, and automatic
# software GLES2 (llvmpipe) fallback when no hardware render node is usable.
#
# Usage: ./tests/test-renderer-init.sh [somewm] [somewm-client]

set -u

SOMEWM_ARG="${1:-./build-test/somewm}"
CLIENT_ARG="${2:-./build-test/somewm-client}"

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"

for bin in "$SOMEWM_ARG" "$CLIENT_ARG"; do
    if [ ! -x "$bin" ]; then
        echo "Error: binary not found at $bin" >&2
        echo "Run 'make build-test' first" >&2
        exit 1
    fi
done
SOMEWM="$(realpath "$SOMEWM_ARG")"
CLIENT="$(realpath "$CLIENT_ARG")"

START_TIMEOUT=15
TERM_TIMEOUT=5

TMP_DIR="$(mktemp -d)"
RUNTIME_DIR="$TMP_DIR/runtime"
EMPTY_EGL_DIR="$TMP_DIR/empty-egl"
mkdir -p "$RUNTIME_DIR" "$TMP_DIR/config/somewm" "$EMPTY_EGL_DIR"
chmod 700 "$RUNTIME_DIR"
cp "$ROOT_DIR/tests/rc.lua" "$TMP_DIR/config/somewm/rc.lua"

export WLR_BACKENDS=headless
export WLR_WL_OUTPUTS=1
export NO_AT_BRIDGE=1
export XDG_RUNTIME_DIR="$RUNTIME_DIR"
export XDG_CONFIG_HOME="$TMP_DIR/config"
export LUA_PATH="$ROOT_DIR/lua/?.lua;$ROOT_DIR/lua/?/init.lua;$ROOT_DIR/tests/?.lua;;"
unset DISPLAY WAYLAND_DISPLAY SOMEWM_SOCKET
unset WLR_RENDERER WLR_RENDERER_FORCE_SOFTWARE WLR_RENDER_DRM_DEVICE

SOCKET="$XDG_RUNTIME_DIR/somewm-socket"
LOG=""
SOMEWM_PID=""

cleanup() {
    [ -n "$SOMEWM_PID" ] && kill -KILL "$SOMEWM_PID" 2>/dev/null
    rm -rf "$TMP_DIR" 2>/dev/null
    return 0
}
trap cleanup EXIT INT TERM

fail() {
    echo "--- FAIL: $1"
    if [ -n "$LOG" ] && [ -f "$LOG" ]; then
        echo "Last 30 lines of somewm log:"
        tail -30 "$LOG" 2>/dev/null | sed 's/^/    /'
    fi
    exit 1
}

wait_and_verify_ipc() {
    local label="$1"
    local count=0
    local max=$(( START_TIMEOUT * 10 ))
    while [ ! -S "$SOCKET" ] && [ "$count" -lt "$max" ]; do
        kill -0 "$SOMEWM_PID" 2>/dev/null || fail "$label: somewm exited during startup"
        sleep 0.1
        count=$(( count + 1 ))
    done
    [ -S "$SOCKET" ] || fail "$label: timed out waiting for IPC socket (${START_TIMEOUT}s)"

    local reply
    reply="$("$CLIENT" eval 'return 42' 2>&1)" || fail "$label: somewm-client failed: $reply"
    case "$reply" in
        *42*) ;;
        *) fail "$label: unexpected IPC reply '$reply'" ;;
    esac
}

stop_cleanly() {
    local label="$1"
    kill -TERM "$SOMEWM_PID" 2>/dev/null || true
    ( sleep "$TERM_TIMEOUT"; touch "$TMP_DIR/forced"; kill -KILL "$SOMEWM_PID" 2>/dev/null ) &
    local watchdog_pid=$!
    local status=0
    wait "$SOMEWM_PID" 2>/dev/null || status=$?
    kill "$watchdog_pid" 2>/dev/null || true
    wait "$watchdog_pid" 2>/dev/null || true
    SOMEWM_PID=""
    if [ -f "$TMP_DIR/forced" ]; then
        rm -f "$TMP_DIR/forced"
        fail "$label: SIGTERM ignored"
    fi
    [ "$status" -lt 128 ] || fail "$label: exited with signal status $status"
}

run_start_case() {
    local label="$1"
    local expect_pattern="$2"
    shift 2
    LOG="$TMP_DIR/${label}.log"
    rm -f "$SOCKET" "$LOG"

    "$@" >"$LOG" 2>&1 &
    SOMEWM_PID=$!
    wait_and_verify_ipc "$label"
    stop_cleanly "$label"

    if [ -n "$expect_pattern" ]; then
        grep -qF "$expect_pattern" "$LOG" ||
            fail "$label: log missing '$expect_pattern'"
    fi
    echo "--- PASS: $label"
}

run_fail_case() {
    local label="$1"
    local expect_pattern="$2"
    local forbid_pattern="$3"
    shift 3
    LOG="$TMP_DIR/${label}.log"
    rm -f "$SOCKET" "$LOG"

    env "$@" "$SOMEWM" >"$LOG" 2>&1 &
    SOMEWM_PID=$!
    local status=0
    wait "$SOMEWM_PID" 2>/dev/null || status=$?
    SOMEWM_PID=""

    [ "$status" -ne 0 ] || fail "$label: expected non-zero exit status, got 0"
    [ "$status" -lt 128 ] || fail "$label: expected clean failure exit status < 128, got $status"
    grep -qF "$expect_pattern" "$LOG" ||
        fail "$label: log missing '$expect_pattern'"
    if [ -n "$forbid_pattern" ] && grep -qF "$forbid_pattern" "$LOG"; then
        fail "$label: log unexpectedly contained '$forbid_pattern'"
    fi
    echo "--- PASS: $label (exit $status)"
}

has_render_node() {
    local node
    for node in /dev/dri/renderD*; do
        [ -e "$node" ] && return 0
    done
    return 1
}

if has_render_node; then
    run_start_case "default-auto" "" "$SOMEWM"
else
    run_start_case "default-auto-no-gpu" "falling back to software GLES2" "$SOMEWM"
fi

run_start_case "ignore-pixman" "ignoring unsupported WLR_RENDERER=pixman" \
    env WLR_RENDERER=pixman "$SOMEWM"

run_start_case "ignore-vulkan" "ignoring unsupported WLR_RENDERER=vulkan" \
    env WLR_RENDERER=vulkan "$SOMEWM"

run_start_case "force-software" "using software GLES2 rendering (WLR_RENDERER_FORCE_SOFTWARE=1)" \
    env WLR_RENDERER_FORCE_SOFTWARE=1 "$SOMEWM"

run_fail_case "bad-render-device" \
    "WLR_RENDER_DRM_DEVICE" \
    "falling back to software GLES2" \
    WLR_RENDER_DRM_DEVICE=/dev/null

run_fail_case "no-egl-software" \
    "couldn't create GLES2 renderer" \
    "" \
    WLR_RENDERER_FORCE_SOFTWARE=1 \
    __EGL_VENDOR_LIBRARY_DIRS="$EMPTY_EGL_DIR" \
    LIBGL_DRIVERS_PATH="$EMPTY_EGL_DIR"

run_fail_case "no-egl-auto" \
    "couldn't create GLES2 renderer" \
    "" \
    __EGL_VENDOR_LIBRARY_DIRS="$EMPTY_EGL_DIR" \
    LIBGL_DRIVERS_PATH="$EMPTY_EGL_DIR"

if has_render_node; then
    if unshare -r -m sh -c 'mount -t tmpfs tmpfs /dev/dri && true' 2>/dev/null; then
        run_start_case "hidden-dri-fallback" "falling back to software GLES2" \
            unshare -r -m sh -c 'mount -t tmpfs tmpfs /dev/dri && exec "$1"' sh "$SOMEWM"
    else
        echo "--- SKIP: hidden-dri-fallback (unprivileged mount namespaces unavailable)"
    fi
fi

echo "PASS"
exit 0
