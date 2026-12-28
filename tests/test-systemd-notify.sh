#!/usr/bin/env bash
#
# Verify somewm sends READY=1 to NOTIFY_SOCKET (filesystem and @abstract)
# after rc.lua completes, and unsets NOTIFY_SOCKET before rc.lua or -s runs.
#
# Usage: ./tests/test-systemd-notify.sh [path-to-somewm-binary]

set -eu

SOMEWM_ARG="${1:-./build-test/somewm}"
ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"

if [ ! -x "$SOMEWM_ARG" ]; then
    echo "Error: somewm binary not found at $SOMEWM_ARG" >&2
    echo "Run 'make build-test' first" >&2
    exit 1
fi
SOMEWM="$(cd "$(dirname "$SOMEWM_ARG")" && pwd)/$(basename "$SOMEWM_ARG")"

if ! command -v python3 >/dev/null 2>&1; then
    echo "Error: python3 is required for test-systemd-notify.sh" >&2
    exit 1
fi

TMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TMP_DIR" 2>/dev/null || true' EXIT INT TERM

python3 - "$SOMEWM" "$ROOT_DIR" "$TMP_DIR" <<'PYEOF'
import os
from pathlib import Path
import select
import signal
import socket
import subprocess
import sys
import time

somewm_bin, root_dir, tmp_dir = sys.argv[1], Path(sys.argv[2]), Path(sys.argv[3])
base_rc = (root_dir / "tests" / "rc.lua").read_text(encoding="utf-8")


def run_case(name, abstract):
    case_dir = tmp_dir / name
    runtime_dir = case_dir / "runtime"
    config_dir = case_dir / "config" / "somewm"
    runtime_dir.mkdir(parents=True, mode=0o700)
    config_dir.mkdir(parents=True)

    rc_marker = case_dir / "rc_notify.txt"
    startup_marker = case_dir / "startup_notify.txt"
    log_path = case_dir / "somewm.log"

    probe = (
        f'\nlocal _f = assert(io.open({str(rc_marker)!r}, "w"))\n'
        '_f:write(tostring(os.getenv("NOTIFY_SOCKET")))\n'
        '_f:close()\n'
    )
    (config_dir / "rc.lua").write_text(base_rc + probe, encoding="utf-8")

    sock = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
    if abstract:
        notify_env = f"@somewm-test-notify-{os.getpid()}-{name}"
        sock.bind("\0" + notify_env[1:])
    else:
        notify_env = str(case_dir / "notify.sock")
        sock.bind(notify_env)

    env = os.environ.copy()
    for var in ("DISPLAY", "WAYLAND_DISPLAY", "SOMEWM_SOCKET"):
        env.pop(var, None)
    env.update({
        "WLR_BACKENDS": "headless",
        "WLR_RENDERER": env.get("WLR_RENDERER", "gles2"),
        "WLR_RENDERER_FORCE_SOFTWARE": env.get("WLR_RENDERER_FORCE_SOFTWARE", "1"),
        "WLR_WL_OUTPUTS": "1",
        "NO_AT_BRIDGE": "1",
        "XDG_RUNTIME_DIR": str(runtime_dir),
        "XDG_CONFIG_HOME": str(case_dir / "config"),
        "LUA_PATH": f"{root_dir}/lua/?.lua;{root_dir}/lua/?/init.lua;{root_dir}/tests/?.lua;;",
        "SOMEWM_SKIP_INSTALLED_LUA": "1",
        "NOTIFY_SOCKET": notify_env,
    })

    startup_cmd = f'printf "%s" "${{NOTIFY_SOCKET-UNSET}}" > "{startup_marker}"'
    log_file = open(log_path, "wb")
    proc = subprocess.Popen(
        [somewm_bin, "-s", startup_cmd],
        env=env,
        stdout=log_file,
        stderr=subprocess.STDOUT,
    )

    try:
        deadline = time.monotonic() + 15.0
        payload = None
        while time.monotonic() < deadline:
            ready, _, _ = select.select([sock], [], [], min(0.2, max(0.05, deadline - time.monotonic())))
            if ready:
                payload = sock.recv(4096)
                break
            if proc.poll() is not None:
                raise AssertionError(f"{name}: somewm exited early with code {proc.returncode}")

        if payload != b"READY=1":
            raise AssertionError(f"{name}: expected b'READY=1', got {payload!r}")
        if not rc_marker.exists():
            raise AssertionError(f"{name}: READY=1 arrived before rc.lua finished")
        if (rc_val := rc_marker.read_text(encoding="utf-8")) != "nil":
            raise AssertionError(f"{name}: rc.lua saw NOTIFY_SOCKET={rc_val!r}, expected 'nil'")

        cmd_deadline = time.monotonic() + 5.0
        while not startup_marker.exists() and time.monotonic() < cmd_deadline:
            time.sleep(0.05)
        if not startup_marker.exists():
            raise AssertionError(f"{name}: startup_cmd did not write marker")
        if (startup_val := startup_marker.read_text(encoding="utf-8")) != "UNSET":
            raise AssertionError(f"{name}: startup_cmd inherited NOTIFY_SOCKET={startup_val!r}")

        proc.send_signal(signal.SIGTERM)
        try:
            exit_code = proc.wait(timeout=5.0)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
            raise AssertionError(f"{name}: somewm did not exit on SIGTERM")
        if exit_code != 0:
            raise AssertionError(f"{name}: somewm exited with status {exit_code}")

        print(f"--- PASS: {name} ({notify_env})")
    except Exception:
        if proc.poll() is None:
            proc.kill()
            proc.wait()
        log_file.close()
        lines = log_path.read_text(encoding="utf-8", errors="replace").splitlines()[-30:]
        sys.stderr.write(f"Last lines of {name} log:\n" + "\n".join("    " + l for l in lines) + "\n")
        raise
    finally:
        sock.close()
        if not log_file.closed:
            log_file.close()


run_case("filesystem-socket", abstract=False)
run_case("abstract-socket", abstract=True)
print("PASS")
PYEOF
