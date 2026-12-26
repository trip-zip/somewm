#!/usr/bin/env bash
#
# Test suite for somewm-client --help, help, completions, --help safety
# guards, live fallback for custom rc.lua commands, and catalog parity.
#
# Usage: ./tests/test-client-help.sh [path-to-somewm] [path-to-somewm-client]

set -euo pipefail

SOMEWM="${1:-./build-test/somewm}"
SOMEWM_CLIENT="${2:-./build-test/somewm-client}"

if [ ! -x "$SOMEWM" ]; then
    echo "Error: somewm binary not found at $SOMEWM" >&2
    exit 1
fi
if [ ! -x "$SOMEWM_CLIENT" ]; then
    echo "Error: somewm-client binary not found at $SOMEWM_CLIENT" >&2
    exit 1
fi

REPO_ROOT=$(cd "$(dirname "$0")/.." && pwd)
TEST_RC="$REPO_ROOT/tests/rc.lua"

TMP_DIR=$(mktemp -d)
chmod 700 "$TMP_DIR"
SOMEWM_PID=""

cleanup() {
    if [ -n "$SOMEWM_PID" ] && kill -0 "$SOMEWM_PID" 2>/dev/null; then
        kill "$SOMEWM_PID" 2>/dev/null || true
        wait "$SOMEWM_PID" 2>/dev/null || true
    fi
    rm -rf "$TMP_DIR"
}
trap cleanup EXIT INT TERM

pass_count=0
fail_count=0

pass() {
    echo "  ok: $1"
    pass_count=$((pass_count + 1))
}

fail() {
    echo "  FAIL: $1"
    fail_count=$((fail_count + 1))
}

check_eq() {
    local desc="$1"
    local actual="$2"
    local expected="$3"
    if [ "$actual" = "$expected" ]; then
        pass "$desc"
    else
        fail "$desc (expected '$expected', got '$actual')"
    fi
}

check_contains() {
    local desc="$1"
    local text="$2"
    local needle="$3"
    if printf '%s\n' "$text" | grep -qF -- "$needle"; then
        pass "$desc"
    else
        fail "$desc (missing '$needle')"
    fi
}

check_not_contains() {
    local desc="$1"
    local text="$2"
    local needle="$3"
    if printf '%s\n' "$text" | grep -qF -- "$needle"; then
        fail "$desc (unexpected '$needle')"
    else
        pass "$desc"
    fi
}

run_capture() {
    local out_file="$TMP_DIR/stdout"
    local err_file="$TMP_DIR/stderr"
    set +e
    "$@" >"$out_file" 2>"$err_file"
    RC=$?
    set -e
    OUT=$(cat "$out_file")
    ERR=$(cat "$err_file")
}

# =====================================================================
# Offline tests (no compositor running, empty runtime dir)
# =====================================================================
echo "Offline tests:"
export XDG_RUNTIME_DIR="$TMP_DIR/offline"
mkdir -p "$XDG_RUNTIME_DIR"
chmod 700 "$XDG_RUNTIME_DIR"
unset SOMEWM_SOCKET || true

run_capture "$SOMEWM_CLIENT" --help
check_eq "--help exits 0" "$RC" "0"
check_eq "--help leaves stderr empty" "$ERR" ""
LINE_COUNT=$(printf '%s\n' "$OUT" | wc -l)
if [ "$LINE_COUNT" -lt 55 ]; then
    pass "--help is compact ($LINE_COUNT lines)"
else
    fail "--help is too long ($LINE_COUNT lines)"
fi
check_contains "--help mentions tag" "$OUT" "tag"
check_contains "--help mentions client" "$OUT" "client"
check_contains "--help mentions test" "$OUT" "test"
check_contains "--help mentions --help-all" "$OUT" "--help-all"

run_capture "$SOMEWM_CLIENT" -h
check_eq "-h exits 0" "$RC" "0"
check_eq "-h leaves stderr empty" "$ERR" ""
check_contains "-h mentions --help-all" "$OUT" "--help-all"

run_capture "$SOMEWM_CLIENT" --help-all
check_eq "--help-all exits 0" "$RC" "0"
check_eq "--help-all leaves stderr empty" "$ERR" ""
check_contains "--help-all includes mwfact" "$OUT" "mwfact"
check_contains "--help-all includes layout" "$OUT" "layout"
check_contains "--help-all includes mousegrabber" "$OUT" "mousegrabber"

run_capture "$SOMEWM_CLIENT"
check_eq "no args exits 1" "$RC" "1"
check_eq "no args leaves stdout empty" "$OUT" ""
check_contains "no args prints usage on stderr" "$ERR" "Usage:"

run_capture "$SOMEWM_CLIENT" tag --help
check_eq "tag --help exits 0" "$RC" "0"
check_eq "tag --help leaves stderr empty" "$ERR" ""
check_contains "tag --help includes view" "$OUT" "view"
check_contains "tag --help includes mwfact" "$OUT" "mwfact"
check_not_contains "tag --help excludes client subcommand movetotag" "$OUT" "movetotag"

run_capture "$SOMEWM_CLIENT" tag view --help
check_eq "tag view --help exits 0" "$RC" "0"
check_eq "tag view --help leaves stderr empty" "$ERR" ""
check_contains "tag view --help includes usage" "$OUT" "tag view <N>"

run_capture "$SOMEWM_CLIENT" tag
check_eq "bare tag exits 1" "$RC" "1"
check_contains "bare tag prints group help on stderr" "$ERR" "tag <SUBCOMMAND>"
check_not_contains "bare tag does not attempt connection" "$ERR" "Failed to connect"

for cmd_args in \
    "quit --help" \
    "restart --help" \
    "reload --help" \
    "lock --help" \
    "layout next --help" \
    "screenshot save --help" \
    "exec --help" \
    "eval --help" \
    "notify --help" \
    "--subscribe --help" \
    "subscribe --help" \
    "--json quit --help" \
    "test --help" \
    "test start --help" \
    "test stop --help" \
    "test reload --help" \
    "test run --help"
do
    # shellcheck disable=SC2086
    run_capture "$SOMEWM_CLIENT" $cmd_args
    check_eq "$cmd_args exits 0" "$RC" "0"
    check_eq "$cmd_args stderr empty" "$ERR" ""
    check_contains "$cmd_args prints Usage" "$OUT" "Usage:"
done

for help_args in \
    "help" \
    "help tag" \
    "help tag view" \
    "help quit" \
    "help --all"
do
    # shellcheck disable=SC2086
    run_capture "$SOMEWM_CLIENT" $help_args
    check_eq "$help_args exits 0" "$RC" "0"
    check_eq "$help_args stderr empty" "$ERR" ""
    check_contains "$help_args prints Usage" "$OUT" "Usage:"
done

run_capture "$SOMEWM_CLIENT" bogus --help
check_eq "unknown bogus --help exits 1" "$RC" "1"
check_contains "unknown bogus --help reports unknown command" "$ERR" "unknown command"
check_not_contains "unknown bogus --help hides connect error" "$ERR" "Failed to connect"

# Completions
run_capture "$SOMEWM_CLIENT" --completions bash
check_eq "--completions bash exits 0" "$RC" "0"
if printf '%s\n' "$OUT" | bash -n; then
    pass "--completions bash passes bash -n"
else
    fail "--completions bash failed bash -n"
fi
for word in rebuild commands mousegrabber maximized_horizontal test help; do
    check_contains "bash completions include $word" "$OUT" "$word"
done

run_capture "$SOMEWM_CLIENT" --completions zsh
check_eq "--completions zsh exits 0" "$RC" "0"
for word in rebuild commands mousegrabber maximized_horizontal test help; do
    check_contains "zsh completions include $word" "$OUT" "$word"
done

run_capture "$SOMEWM_CLIENT" --completions fish
check_eq "--completions fish exits 0" "$RC" "0"
for word in rebuild commands mousegrabber maximized_horizontal test help; do
    check_contains "fish completions include $word" "$OUT" "$word"
done

# =====================================================================
# Live tests (headless compositor)
# =====================================================================
echo "Live tests:"
LIVE_DIR="$TMP_DIR/live"
mkdir -p "$LIVE_DIR"
chmod 700 "$LIVE_DIR"
export XDG_RUNTIME_DIR="$LIVE_DIR"
export SOMEWM_SOCKET="$LIVE_DIR/somewm.sock"

WLR_BACKENDS=headless \
WLR_RENDERER=gles2 \
WLR_RENDERER_FORCE_SOFTWARE=1 \
    "$SOMEWM" -c "$TEST_RC" >"$TMP_DIR/somewm.log" 2>&1 &
SOMEWM_PID=$!

# Wait for IPC socket
for _ in $(seq 1 100); do
    if [ -S "$SOMEWM_SOCKET" ]; then
        break
    fi
    if ! kill -0 "$SOMEWM_PID" 2>/dev/null; then
        echo "Error: headless somewm exited early:" >&2
        cat "$TMP_DIR/somewm.log" >&2
        exit 1
    fi
    sleep 0.1
done

if [ ! -S "$SOMEWM_SOCKET" ]; then
    echo "Error: timed out waiting for $SOMEWM_SOCKET" >&2
    exit 1
fi

# Destructive --help commands do not execute
LAYOUT_BEFORE=$("$SOMEWM_CLIENT" layout get | tail -n +2 | tr -d '\r\n')
for cmd_args in "quit --help" "reload --help" "layout next --help"; do
    # shellcheck disable=SC2086
    run_capture "$SOMEWM_CLIENT" $cmd_args
    check_eq "live $cmd_args exits 0" "$RC" "0"
done
PING_OUT=$("$SOMEWM_CLIENT" ping)
check_contains "compositor still responds after --help commands" "$PING_OUT" "PONG"
LAYOUT_AFTER=$("$SOMEWM_CLIENT" layout get | tail -n +2 | tr -d '\r\n')
check_eq "layout unchanged after layout next --help" "$LAYOUT_AFTER" "$LAYOUT_BEFORE"

# Raw socket defense-in-depth
raw_ipc_send() {
    python3 - "$SOMEWM_SOCKET" "$1" <<'PY'
import socket, sys
s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
s.connect(sys.argv[1])
s.sendall((sys.argv[2] + "\n").encode("utf-8"))
chunks = []
while True:
    data = s.recv(4096)
    if not data:
        break
    chunks.append(data)
    if b"\n\n" in b"".join(chunks):
        break
s.close()
print(b"".join(chunks).decode("utf-8", "replace"), end="")
PY
}

RAW_QUIT=$(raw_ipc_send "quit --help")
check_contains "raw socket quit --help returns Usage" "$RAW_QUIT" "Usage: somewm-client quit"

RAW_TAG=$(raw_ipc_send "tag --help")
check_contains "raw socket tag --help returns OK" "$RAW_TAG" "OK"
check_contains "raw socket tag --help lists tag view" "$RAW_TAG" "tag view"

PING_OUT=$("$SOMEWM_CLIENT" ping)
check_contains "compositor still alive after raw socket --help" "$PING_OUT" "PONG"

# Payload forwarding
run_capture "$SOMEWM_CLIENT" exec true --help
check_eq "exec true --help exits 0" "$RC" "0"
check_contains "exec true --help spawns command" "$OUT" "Spawned: true --help"

# Custom rc.lua command metadata and live fallback
"$SOMEWM_CLIENT" eval "require('awful.ipc').register('custom.greet', function(who) return 'hi ' .. (who or '') end, { usage = 'custom greet <who>', summary = 'Greet someone' })" >/dev/null

run_capture "$SOMEWM_CLIENT" custom --help
check_eq "custom --help exits 0" "$RC" "0"
check_contains "custom --help shows usage" "$OUT" "custom greet <who>"
check_contains "custom --help shows summary" "$OUT" "Greet someone"
check_not_contains "custom --help strips OK header" "$OUT" "OK"

run_capture "$SOMEWM_CLIENT" custom greet --help
check_eq "custom greet --help exits 0" "$RC" "0"
check_contains "custom greet --help shows usage" "$OUT" "Usage: somewm-client custom greet <who>"
check_contains "custom greet --help shows summary" "$OUT" "Greet someone"
check_not_contains "custom greet --help strips OK header" "$OUT" "OK"

run_capture "$SOMEWM_CLIENT" help custom
check_eq "help custom exits 0" "$RC" "0"
check_contains "help custom shows summary" "$OUT" "Greet someone"

run_capture "$SOMEWM_CLIENT" help custom greet
check_eq "help custom greet exits 0" "$RC" "0"
check_contains "help custom greet shows usage" "$OUT" "Usage: somewm-client custom greet <who>"

# Catalog parity: every registered built-in command appears in --help-all
HELP_ALL=$("$SOMEWM_CLIENT" --help-all)
COMMANDS_OUT=$("$SOMEWM_CLIENT" commands)
missing_cmds=""
while IFS= read -r line; do
    [ -z "$line" ] && continue
    [ "$line" = "OK" ] && continue
    [ "$line" = "custom.greet" ] && continue
    display="${line/./ }"
    if ! printf '%s\n' "$HELP_ALL" | grep -qE "(^|[[:space:]])${display}([[:space:]]|$)"; then
        missing_cmds="$missing_cmds $line"
    fi
done <<< "$COMMANDS_OUT"
if [ -z "$missing_cmds" ]; then
    pass "catalog parity: all registered commands present in --help-all"
else
    fail "catalog parity: missing from --help-all:$missing_cmds"
fi

echo
echo "Passed: $pass_count"
echo "Failed: $fail_count"
[ "$fail_count" -eq 0 ]
