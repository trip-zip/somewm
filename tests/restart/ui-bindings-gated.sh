#!/usr/bin/env bash
# Default sessions must not expose node, screen.tree, client.parent,
# client.children, or require("ui").

. "$(dirname "$0")/lib.sh"

sw_require_helper test-fullscreen-client

box=$(sw_sandbox)
mkdir -p "$box/cwd/lua" "$box/home" "$box/config/somewm"
cp "$ROOT_DIR/tests/rc.lua" "$box/config/somewm/rc.lua"
ln -s "$ROOT_DIR/lua/"* "$box/cwd/lua/"
rm -f "$box/cwd/lua/ui"

sw_start_env hr-ui-gate "$box/cwd" \
    -u SOMEWM_INTERNAL_UI_TEST \
    -u LUA_PATH \
    HOME="$box/home" \
    XDG_CONFIG_HOME="$box/config" \
    SOMEWM_SKIP_INSTALLED_LUA=1 \
    || finish

sw_spawn hr-ui-gate "$SW_HELPER" || finish
check_client_appeared hr-ui-gate fullscreen_test || finish

PROBE='assert(node == nil, "node=" .. type(node)); local s = screen[1]; assert(s.tree == nil, "screen.tree=" .. tostring(s.tree)); s.tree = "custom"; assert(s.tree == "custom", "screen.tree readback=" .. tostring(s.tree)); s.tree = nil; local c = client.get()[1]; assert(c ~= nil, "missing client"); assert(c.parent == nil, "c.parent=" .. tostring(c.parent)); assert(c.children == nil, "c.children=" .. tostring(c.children)); local uok, uerr = pcall(require, "ui"); assert(not uok and tostring(uerr):find("not found", 1, true) ~= nil, "require(ui)=" .. tostring(uok) .. ":" .. tostring(uerr)); return "gated"'

check_eval hr-ui-gate "ui and tree bindings absent before reload" "$PROBE" gated

sw_reload hr-ui-gate || finish

check_eval hr-ui-gate "ui and tree bindings absent after reload" "$PROBE" gated
sw_check_log_clean hr-ui-gate "post-reload log"
finish
