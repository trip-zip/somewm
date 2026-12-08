#!/usr/bin/env bash
#
# Test suite for somewm --check mode
#
# Tests the config validator without starting the compositor.
# Creates temporary config fixtures, runs somewm --check, and
# verifies stdout content and exit codes.
#
# Usage: ./tests/test-check-mode.sh [path-to-somewm-binary]

set -e

SOMEWM="${1:-./build-test/somewm}"

# Verify binary exists
if [ ! -x "$SOMEWM" ]; then
    echo "Error: somewm binary not found at $SOMEWM" >&2
    echo "Run 'make build-test' first" >&2
    exit 1
fi

SOMEWM=$(cd "$(dirname "$SOMEWM")" && pwd)/$(basename "$SOMEWM")

# Setup temp directory
TMP_DIR=$(mktemp -d)
trap 'rm -rf "$TMP_DIR"' EXIT INT TERM

# Counters
test_count=0
pass_count=0
fail_count=0

# === Helper Functions ===

write_config() {
    local name="$1"
    local content="$2"
    local dir
    dir=$(dirname "$TMP_DIR/$name")
    mkdir -p "$dir"
    printf '%s\n' "$content" > "$TMP_DIR/$name"
    echo "$TMP_DIR/$name"
}

run_check() {
    local config="$1"
    set +e
    CHECK_STDOUT=$("$SOMEWM" --check "$config" 2>"$TMP_DIR/_stderr")
    CHECK_EXIT=$?
    set -e
    CHECK_STDERR=$(cat "$TMP_DIR/_stderr")
}

pass() {
    test_count=$((test_count + 1))
    pass_count=$((pass_count + 1))
    printf '%s\n' "--- PASS: $1"
}

fail() {
    test_count=$((test_count + 1))
    fail_count=$((fail_count + 1))
    printf '%s\n' "--- FAIL: $1: $2"
}

assert_exit() {
    local name="$1" expected="$2"
    if [ "$CHECK_EXIT" -ne "$expected" ]; then
        fail "$name" "expected exit code $expected, got $CHECK_EXIT"
        return 1
    fi
}

assert_contains() {
    local name="$1" pattern="$2"
    if ! echo "$CHECK_STDOUT" | grep -qF "$pattern"; then
        fail "$name" "stdout missing: '$pattern'"
        return 1
    fi
}

assert_not_contains() {
    local name="$1" pattern="$2"
    if echo "$CHECK_STDOUT" | grep -qF "$pattern"; then
        fail "$name" "stdout should not contain: '$pattern'"
        return 1
    fi
}

# === Group 1: Clean Configs ===

# Installed configs sit beside lua/, but run from an unrelated directory.
# Resolving a library beneath the config directory must not make it user code.
test_installed_library_not_scanned() {
    local name="installed_library_not_scanned" cfg
    cfg=$(write_config "installed/rc.lua" 'require("installed_fixture")')
    write_config "installed/lua/installed_fixture.lua" 'awesome.register_xproperty("test", "boolean")' >/dev/null
    mkdir -p "$TMP_DIR/unrelated"
    pushd "$TMP_DIR/unrelated" >/dev/null
    LUA_PATH="$TMP_DIR/installed/lua/?.lua;;" run_check "$cfg"
    popd >/dev/null
    assert_exit "$name" 0 || return
    assert_contains "$name" "No compatibility issues found" || return
    assert_not_contains "$name" "does nothing" || return
    pass "$name"
}

test_valid_config() {
    local name="valid_config"
    local cfg
    cfg=$(write_config "clean.lua" "local x = 1
return x")
    run_check "$cfg"
    assert_exit "$name" 0 || return
    assert_contains "$name" "No compatibility issues found" || return
    pass "$name"
}

test_empty_config() {
    local name="empty_config"
    local cfg
    cfg=$(write_config "empty.lua" "")
    run_check "$cfg"
    assert_exit "$name" 0 || return
    assert_contains "$name" "No compatibility issues found" || return
    pass "$name"
}

# === Group 2: X11 Pattern Detection ===

test_x11_critical() {
    local name="x11_critical_xrandr"
    local cfg
    cfg=$(write_config "x11_crit.lua" 'local handle = io.popen("xrandr --query")')
    run_check "$cfg"
    assert_exit "$name" 2 || return
    assert_contains "$name" "CRITICAL" || return
    assert_contains "$name" "xrandr" || return
    pass "$name"
}

test_x11_warning() {
    local name="x11_warning_xclip"
    local cfg
    cfg=$(write_config "x11_warn.lua" 'local cmd = "xclip -selection clipboard"')
    run_check "$cfg"
    assert_exit "$name" 1 || return
    assert_contains "$name" "WARNING" || return
    assert_contains "$name" "xclip" || return
    pass "$name"
}

test_x11_commented_ignored() {
    local name="x11_commented_ignored"
    local cfg
    cfg=$(write_config "x11_commented.lua" '-- local handle = io.popen("xrandr --query")
-- local cmd = "xclip -selection"
local x = 1
return x')
    run_check "$cfg"
    assert_exit "$name" 0 || return
    assert_not_contains "$name" "xrandr" || return
    assert_not_contains "$name" "xclip" || return
    pass "$name"
}

test_x11_mixed_severity() {
    local name="x11_mixed_severity"
    local cfg
    cfg=$(write_config "x11_mixed.lua" 'local handle = io.popen("xrandr --query")
local cmd = "xclip -selection clipboard"')
    run_check "$cfg"
    assert_exit "$name" 2 || return
    assert_contains "$name" "CRITICAL" || return
    pass "$name"
}

# === Group 3: Require Scanning ===

test_require_commented_ignored() {
    local name="require_commented_ignored"
    local cfg
    cfg=$(write_config "req_comment.lua" '-- require("nonexistent_module_xyz")
local x = 1
return x')
    run_check "$cfg"
    assert_exit "$name" 0 || return
    assert_not_contains "$name" "nonexistent_module_xyz" || return
    pass "$name"
}

test_require_missing_reported() {
    local name="require_missing_reported"
    local cfg
    cfg=$(write_config "req_missing.lua" 'local _m = require("totally_missing_module_xyz")
return true')
    run_check "$cfg"
    assert_contains "$name" "totally_missing_module_xyz" || return
    assert_contains "$name" "not found on this system" || return
    pass "$name"
}

test_require_stdlib_skipped() {
    local name="require_stdlib_skipped"
    local cfg
    # Verify none of these stdlib modules are reported missing
    cfg=$(write_config "req_stdlib.lua" 'require("string")
require("table")
require("math")
require("io")
require("os")
require("debug")
require("coroutine")
require("package")')
    run_check "$cfg"
    assert_not_contains "$name" "not found on this system" || return
    pass "$name"
}

test_require_awesomewm_skipped() {
    local name="require_awesomewm_skipped"
    local cfg
    # Verify none of these AwesomeWM modules are reported missing
    cfg=$(write_config "req_awesome.lua" 'require("awful")
require("gears")
require("wibox")
require("naughty")
require("beautiful")
require("menubar")
require("ruled")')
    run_check "$cfg"
    assert_not_contains "$name" "not found on this system" || return
    pass "$name"
}

test_require_somewm_module_found() {
    local name="require_somewm_module_found"
    local cfg
    # somewm's own bundled modules resolve through package.path like any other
    cfg=$(write_config "req_somewm.lua" 'require("somewm.layout_animation")')
    run_check "$cfg"
    assert_not_contains "$name" "not found on this system" || return
    pass "$name"
}

test_require_library_not_scanned() {
    local name="require_library_not_scanned"
    local cfg
    # A resolved library is not the user's code: report that it exists, but do
    # not walk into it. awful/screen.lua and awful/client.lua both mention X11
    # tools, so a leak shows up as findings in files the user cannot fix.
    cfg=$(write_config "req_lib_scan.lua" 'require("awful")')
    run_check "$cfg"
    assert_not_contains "$name" "awful/screen.lua" || return
    assert_not_contains "$name" "awful/client.lua" || return
    pass "$name"
}

test_bare_filename_walks_requires() {
    local name="bare_filename_walks_requires"
    # The config directory came from the path alone, so a config named without
    # one left it unset and the whole walk was skipped in silence.
    write_config "bare/mod.lua" 'local lgi = require("lgi")
local Gdk = lgi.require("Gdk")
return Gdk' >/dev/null
    write_config "bare/rc.lua" 'require("mod")' >/dev/null
    set +e
    CHECK_STDOUT=$(cd "$TMP_DIR/bare" && "$SOMEWM" --check rc.lua 2>/dev/null)
    CHECK_EXIT=$?
    set -e
    assert_contains "$name" "mod.lua" || return
    assert_contains "$name" "GDK initialization deadlock" || return
    pass "$name"
}

test_require_method_skipped() {
    local name="require_method_skipped"
    local cfg
    # .require method calls should not be flagged as missing modules
    cfg=$(write_config "req_method.lua" 'local lgi = require("lgi")
local GLib = lgi.require("GLib")
return GLib')
    run_check "$cfg"
    assert_not_contains "$name" "GLib" || return
    pass "$name"
}

test_require_local_module() {
    local name="require_local_module"
    mkdir -p "$TMP_DIR/local_mod"
    printf 'local mymod = require("mymodule")\nreturn mymod\n' > "$TMP_DIR/local_mod/rc.lua"
    printf 'return { version = 1 }\n' > "$TMP_DIR/local_mod/mymodule.lua"
    run_check "$TMP_DIR/local_mod/rc.lua"
    assert_exit "$name" 0 || return
    assert_not_contains "$name" "mymodule" || return
    pass "$name"
}

test_require_init_module() {
    local name="require_init_module"
    mkdir -p "$TMP_DIR/init_mod/mypkg"
    printf 'local mypkg = require("mypkg")\nreturn mypkg\n' > "$TMP_DIR/init_mod/rc.lua"
    printf 'return { version = 1 }\n' > "$TMP_DIR/init_mod/mypkg/init.lua"
    run_check "$TMP_DIR/init_mod/rc.lua"
    assert_exit "$name" 0 || return
    assert_not_contains "$name" "mypkg" || return
    pass "$name"
}

test_require_indented_comment() {
    local name="require_indented_comment"
    local cfg
    cfg=$(write_config "req_indent.lua" '    -- require("nonexistent_indented_xyz")
	-- require("nonexistent_tabbed_xyz")
local x = 1
return x')
    run_check "$cfg"
    assert_exit "$name" 0 || return
    assert_not_contains "$name" "nonexistent_indented_xyz" || return
    assert_not_contains "$name" "nonexistent_tabbed_xyz" || return
    pass "$name"
}

test_require_both_quotes() {
    local name="require_both_quotes"
    local cfg
    cfg=$(write_config "req_quotes.lua" "local _m1 = require(\"missing_double_xyz\")
local _m2 = require('missing_single_xyz')
return true")
    run_check "$cfg"
    assert_contains "$name" "missing_double_xyz" || return
    assert_contains "$name" "missing_single_xyz" || return
    pass "$name"
}

# === Group 4: Syntax Errors ===

test_syntax_error() {
    local name="syntax_error"
    local cfg
    cfg=$(write_config "syntax_err.lua" 'local x = {
    foo = "bar"
    baz = "qux"
}')
    run_check "$cfg"
    assert_exit "$name" 2 || return
    assert_contains "$name" "CRITICAL" || return
    pass "$name"
}

test_syntax_unterminated() {
    local name="syntax_unterminated_string"
    local cfg
    cfg=$(write_config "syntax_unterm.lua" 'local x = "unterminated string')
    run_check "$cfg"
    assert_exit "$name" 2 || return
    assert_contains "$name" "CRITICAL" || return
    pass "$name"
}

# === Group 5: Report Format ===

test_report_header() {
    local name="report_header"
    local cfg
    cfg=$(write_config "header.lua" 'local _m = require("totally_missing_header_xyz")
return true')
    run_check "$cfg"
    assert_contains "$name" "somewm config compatibility report" || return
    assert_contains "$name" "====================================" || return
    pass "$name"
}

test_report_summary() {
    local name="report_summary"
    local cfg
    cfg=$(write_config "summary.lua" 'local _m = require("totally_missing_summary_xyz")
return true')
    run_check "$cfg"
    assert_contains "$name" "Summary:" || return
    pass "$name"
}

test_no_ansi_codes() {
    local name="no_ansi_codes"
    local cfg
    cfg=$(write_config "ansi.lua" 'local handle = io.popen("xrandr --query")')
    run_check "$cfg"
    # ESC character should not appear in piped output
    if echo "$CHECK_STDOUT" | grep -qP '\x1b\['; then
        fail "$name" "stdout contains ANSI escape codes"
        return
    fi
    pass "$name"
}

# === Group 6: Edge Cases ===

test_nonexistent_file() {
    local name="nonexistent_file"
    run_check "$TMP_DIR/does_not_exist.lua"
    assert_exit "$name" 2 || return
    assert_contains "$name" "CRITICAL" || return
    pass "$name"
}

# === Group 7: Inline Suppression ===

test_inline_suppression() {
    local name="inline_suppression"
    local cfg
    cfg=$(write_config "suppress.lua" 'local cmd = "xclip -selection clipboard" -- somewm:ignore
local handle = io.popen("xrandr --query") -- somewm:ignore
return cmd or handle')
    run_check "$cfg"
    assert_exit "$name" 0 || return
    assert_not_contains "$name" "xclip" || return
    assert_not_contains "$name" "xrandr" || return
    pass "$name"
}

test_suppression_scoped() {
    local name="suppression_scoped"
    local cfg
    cfg=$(write_config "suppress_scoped.lua" 'local cmd = "xclip -selection clipboard" -- somewm:ignore
local handle = io.popen("xrandr --query")
return cmd or handle')
    run_check "$cfg"
    assert_exit "$name" 2 || return
    assert_not_contains "$name" "xclip" || return
    assert_contains "$name" "xrandr" || return
    pass "$name"
}

test_suppression_with_reason() {
    local name="suppression_with_reason"
    local cfg
    cfg=$(write_config "suppress_reason.lua" 'local cmd = "xclip -selection" -- somewm:ignore guarded by runtime check
return cmd')
    run_check "$cfg"
    assert_exit "$name" 0 || return
    assert_not_contains "$name" "xclip" || return
    pass "$name"
}

# === Group 8: Check Level ===

test_check_level_critical_only() {
    local name="check_level_critical"
    local cfg
    # Config with only warnings - should pass with --check-level=critical
    cfg=$(write_config "level_warn.lua" 'local cmd = "xclip -selection clipboard"')
    set +e
    CHECK_STDOUT=$("$SOMEWM" --check "$cfg" --check-level=critical 2>"$TMP_DIR/_stderr")
    CHECK_EXIT=$?
    set -e
    CHECK_STDERR=$(cat "$TMP_DIR/_stderr")
    assert_exit "$name" 0 || return
    # Report should still show the warning
    assert_contains "$name" "xclip" || return
    pass "$name"
}

test_check_level_critical_with_critical() {
    local name="check_level_critical_with_crit"
    local cfg
    # Config with critical issue - should fail even with --check-level=critical
    cfg=$(write_config "level_crit.lua" 'local handle = io.popen("xrandr --query")')
    set +e
    CHECK_STDOUT=$("$SOMEWM" --check "$cfg" --check-level=critical 2>"$TMP_DIR/_stderr")
    CHECK_EXIT=$?
    set -e
    CHECK_STDERR=$(cat "$TMP_DIR/_stderr")
    assert_exit "$name" 2 || return
    pass "$name"
}

test_check_level_default() {
    local name="check_level_default"
    local cfg
    # Default behavior unchanged - warnings still cause exit 1
    cfg=$(write_config "level_default.lua" 'local cmd = "xclip -selection clipboard"')
    run_check "$cfg"
    assert_exit "$name" 1 || return
    pass "$name"
}

# === Group 9: GTK/GDK Detection ===

test_gtk_lgi_warning() {
    local name="gtk_lgi_warning"
    local cfg
    cfg=$(write_config "gtk_warn.lua" 'local lgi = require("lgi")
local Gtk = lgi.require("Gtk")
return Gtk')
    run_check "$cfg"
    assert_exit "$name" 1 || return
    assert_contains "$name" "WARNING" || return
    assert_contains "$name" "GTK" || return
    pass "$name"
}

test_gdk_lgi_critical() {
    local name="gdk_lgi_critical"
    local cfg
    cfg=$(write_config "gdk_crit.lua" 'local lgi = require("lgi")
local Gdk = lgi.require("Gdk")
return Gdk')
    run_check "$cfg"
    assert_exit "$name" 2 || return
    assert_contains "$name" "CRITICAL" || return
    assert_contains "$name" "GDK" || return
    pass "$name"
}

# === Run All Tests ===

test_valid_config
test_installed_library_not_scanned
test_empty_config
test_x11_critical
test_x11_warning
test_x11_commented_ignored
test_x11_mixed_severity
test_require_commented_ignored
test_require_missing_reported
test_require_stdlib_skipped
test_require_awesomewm_skipped
test_require_somewm_module_found
test_require_library_not_scanned
test_bare_filename_walks_requires
test_require_method_skipped
test_require_local_module
test_require_init_module
test_require_indented_comment
test_require_both_quotes
test_syntax_error
test_syntax_unterminated
test_report_header
test_report_summary
test_no_ansi_codes
test_nonexistent_file
test_inline_suppression
test_suppression_scoped
test_suppression_with_reason
test_check_level_critical_only
test_check_level_critical_with_critical
test_check_level_default
test_gtk_lgi_warning
test_gdk_lgi_critical

# A pattern named in a comment must not hide a real use further down the file.
# Only the first occurrence used to be examined, so the comment consumed it.
test_comment_does_not_mask_later_use() {
    local name="comment_does_not_mask_later_use"
    local cfg
    cfg=$(write_config "masked.lua" '-- we used to spawn "picom here
local cmd = "picom -b"
return cmd')
    run_check "$cfg"
    assert_contains "$name" "masked.lua:2" || return
    pass "$name"
}
test_comment_does_not_mask_later_use

# GdkPixbuf decodes images and opens no display, so it is not the GDK hazard.
test_gdkpixbuf_is_not_gdk() {
    local name="gdkpixbuf_is_not_gdk"
    local cfg
    cfg=$(write_config "pixbuf.lua" 'local lgi = require("lgi")
local GdkPixbuf = lgi.require("GdkPixbuf", "2.0")
return GdkPixbuf')
    run_check "$cfg"
    assert_exit "$name" 0 || return
    assert_not_contains "$name" "GDK initialization deadlock" || return
    pass "$name"
}
test_gdkpixbuf_is_not_gdk

# A GTK main loop started inside the compositor never hands control back.
test_gtk_application_is_critical() {
    local name="gtk_application_is_critical"
    local cfg
    cfg=$(write_config "gtkapp.lua" 'local lgi = require("lgi")
local Gtk = lgi.require("Gtk", "3.0")
local app = Gtk.Application({ application_id = "test.app" })
return app:run()')
    run_check "$cfg"
    assert_exit "$name" 2 || return
    assert_contains "$name" "GTK app inside the compositor" || return
    assert_contains "$name" "separate process" || return
    pass "$name"
}
test_gtk_application_is_critical

# get_default() needs gtk_init, which the compositor stubs out, so it is nil.
test_icontheme_get_default_warns() {
    local name="icontheme_get_default_warns"
    local cfg
    cfg=$(write_config "icontheme.lua" 'local lgi = require("lgi")
local Gtk = lgi.require("Gtk", "3.0")
local theme = Gtk.IconTheme.get_default()
return theme')
    run_check "$cfg"
    assert_exit "$name" 1 || return
    assert_contains "$name" "IconTheme.get_default() - returns nil" || return
    assert_contains "$name" "IconTheme.new()" || return
    pass "$name"
}
test_icontheme_get_default_warns

# xrdb was only detected inside io.popen, so os.execute and a plain spawn
# went unreported. It now has a bare form like xset and xclip.
test_xrdb_bare_warns() {
    local name="xrdb_bare_warns"
    local cfg
    cfg=$(write_config "xrdb.lua" 'os.execute("xrdb " .. os.getenv("HOME") .. "/.Xresources")')
    run_check "$cfg"
    assert_exit "$name" 1 || return
    assert_contains "$name" "xrdb Xresources loading" || return
    pass "$name"
}
test_xrdb_bare_warns

# Four patterns describe xclip ("xclip, 'xclip, | xclip, " xclip "), and more
# than one can match the same line. The report should name it once.
test_overlapping_patterns_report_once() {
    local name="overlapping_patterns_report_once"
    local cfg
    cfg=$(write_config "dupe.lua" 'local cmd = "xclip -selection clipboard | xclip -i"')
    run_check "$cfg"
    local hits
    hits=$(echo "$CHECK_STDOUT" | grep -c "xclip clipboard tool")
    if [ "$hits" -ne 1 ]; then
        fail "$name" "expected 1 xclip finding, got $hits"
        return
    fi
    pass "$name"
}
test_overlapping_patterns_report_once

# require("pkg.mod." .. name) yields a trailing dot, which used to resolve to
# <dir>/pkg/mod//init.lua and scan the same file a second time.
test_dynamic_require_not_scanned_twice() {
    local name="dynamic_require_not_scanned_twice"
    local cfg
    mkdir -p "$TMP_DIR/widgets"
    printf '%s\n' 'local cmd = "maim -s"' > "$TMP_DIR/widgets/init.lua"
    cfg=$(write_config "dyn.lua" 'local w = require("widgets")
for _, k in ipairs({"a"}) do w[k] = require("widgets." .. k) end')
    run_check "$cfg"
    assert_not_contains "$name" "//init.lua" || return
    local hits
    hits=$(echo "$CHECK_STDOUT" | grep -c "maim screenshot tool")
    if [ "$hits" -ne 1 ]; then
        fail "$name" "expected 1 maim finding, got $hits"
        return
    fi
    pass "$name"
}
test_dynamic_require_not_scanned_twice

# xsettingsd is a different program from xset, and needs different advice.
test_xsettingsd_is_not_xset() {
    local name="xsettingsd_is_not_xset"
    local cfg
    cfg=$(write_config "xsd.lua" 'os.execute("xsettingsd --config /etc/xsettingsd &")')
    run_check "$cfg"
    assert_contains "$name" "xsettingsd XSETTINGS daemon" || return
    assert_not_contains "$name" "xset display settings" || return
    pass "$name"
}
test_xsettingsd_is_not_xset

# A path or a local named xsettingsd is not a spawn of it.
test_xsettingsd_name_is_not_a_spawn() {
    local name="xsettingsd_name_is_not_a_spawn"
    local cfg
    cfg=$(write_config "xsdname.lua" 'local xsettingsd = dir .. "xsettingsd"
local f = io.open(xsettingsd, "r")')
    run_check "$cfg"
    assert_not_contains "$name" "xsettingsd XSETTINGS daemon" || return
    pass "$name"
}
test_xsettingsd_name_is_not_a_spawn

# A real xset call still has to be caught.
test_xset_still_warns() {
    local name="xset_still_warns"
    local cfg
    cfg=$(write_config "xset.lua" 'awful.spawn("xset s on +dpms")')
    run_check "$cfg"
    assert_contains "$name" "xset display settings" || return
    pass "$name"
}
test_xset_still_warns

# A missing module used to be reported at line 0.
test_missing_module_has_line_number() {
    local name="missing_module_has_line_number"
    local cfg
    cfg=$(write_config "modline.lua" '-- padding
-- padding
local _m = require("totally_missing_module_xyz")')
    run_check "$cfg"
    assert_contains "$name" "modline.lua:3" || return
    assert_not_contains "$name" "modline.lua:0" || return
    pass "$name"
}
test_missing_module_has_line_number

# get_xproperty and set_xproperty are not bound at all, so calling either
# raises and the config never loads. register_xproperty is a real no-op stub.
test_xproperty_get_is_critical() {
    local name="xproperty_get_is_critical"
    local cfg
    cfg=$(write_config "xprop_get.lua" 'local seen = awesome.get_xproperty("restarted")')
    run_check "$cfg"
    assert_exit "$name" 2 || return
    assert_contains "$name" "awesome.get_xproperty() - not defined" || return
    assert_contains "$name" "awesome.startup" || return
    pass "$name"
}
test_xproperty_get_is_critical

test_xproperty_register_stays_warning() {
    local name="xproperty_register_stays_warning"
    local cfg
    cfg=$(write_config "xprop_reg.lua" 'awesome.register_xproperty("restarted", "boolean")')
    run_check "$cfg"
    assert_exit "$name" 1 || return
    assert_contains "$name" "does nothing" || return
    pass "$name"
}
test_xproperty_register_stays_warning

# === Group 10: Removed and Changed API Detection ===

test_removed_20_modules_and_shims() {
    local name="removed_20_modules_and_shims"
    local cfg
    cfg=$(write_config "rem_20_mod.lua" 'local awful = require("awful")
local gears = require("gears")
local wibox = require("wibox")
local _level = awesome.api_level
gears.wallpaper.maximized("x.png")
awful.util.spawn("kitty")
awful.rules.rules = {}
local m = wibox.layout.margin()
return _level, m')
    run_check "$cfg"
    assert_exit "$name" 2 || return
    assert_contains "$name" "awesome.api_level - removed in somewm 2.0" || return
    assert_contains "$name" "gears.wallpaper - removed in somewm 2.0" || return
    assert_contains "$name" "awful.util - removed in somewm 2.0" || return
    assert_contains "$name" "awful.rules - removed in somewm 2.0" || return
    assert_contains "$name" "wibox.layout.margin - removed in somewm 2.0" || return
    assert_contains "$name" "https://somewm.org/docs/2.0/getting-started/upgrading-from-1.4#wallpapers-modules-and-helper-functions" || return
    pass "$name"
}
test_removed_20_modules_and_shims

test_removed_20_naughty_core() {
    local name="removed_20_naughty_core"
    local cfg
    cfg=$(write_config "rem_20_naughty.lua" 'local naughty = require("naughty")
naughty.notify({ text = "hi" })
naughty.suspend()
naughty.destroy(nil)
local r = naughty.notificationClosedReason.dismissedByUser
return r')
    run_check "$cfg"
    assert_exit "$name" 2 || return
    assert_contains "$name" "naughty.notify() - removed in somewm 2.0" || return
    assert_contains "$name" "naughty.suspend() - removed in somewm 2.0" || return
    assert_contains "$name" "naughty.destroy() - removed in somewm 2.0" || return
    assert_contains "$name" "naughty.notificationClosedReason - removed in somewm 2.0" || return
    assert_contains "$name" "dismissedByUser - removed in somewm 2.0" || return
    assert_contains "$name" "https://somewm.org/docs/reference/naughty#removed-functions" || return
    pass "$name"
}
test_removed_20_naughty_core

test_removed_20_client_signals() {
    local name="removed_20_client_signals"
    local cfg
    cfg=$(write_config "rem_20_sig.lua" 'client.connect_signal("manage", function() end)
client.connect_signal('\''unmanage'\'', function() end)')
    run_check "$cfg"
    assert_exit "$name" 1 || return
    assert_contains "$name" "client 'manage' signal - removed in somewm 2.0" || return
    assert_contains "$name" "client 'unmanage' signal - removed in somewm 2.0" || return
    assert_contains "$name" "https://somewm.org/docs/2.0/getting-started/upgrading-from-1.4#client-lifecycle-handlers" || return
    pass "$name"
}
test_removed_20_client_signals

test_removed_20_tag_and_client_wrappers() {
    local name="removed_20_tag_and_client_wrappers"
    local cfg
    cfg=$(write_config "rem_20_wrap.lua" 'local awful = require("awful")
awful.tag.setmwfact(0.6)
awful.client.floating.toggle()')
    run_check "$cfg"
    assert_exit "$name" 2 || return
    assert_contains "$name" "awful.tag.setmwfact() - removed in somewm 2.0" || return
    assert_contains "$name" "awful.client.floating.toggle() - removed in somewm 2.0" || return
    pass "$name"
}
test_removed_20_tag_and_client_wrappers

test_removed_20_aliases_and_misc() {
    local name="removed_20_aliases_and_misc"
    local cfg
    cfg=$(write_config "rem_20_alias.lua" 'local gears = require("gears")
local menubar = require("menubar")
client.add_signal("custom")
gears.filesystem.mkdir("/tmp/x")
menubar.get()
local l = {}
l:ajust_ratio(1, 0.1, 0.2, 0.3)
local _d = l:get_dimension()
return _d')
    run_check "$cfg"
    assert_exit "$name" 2 || return
    assert_contains "$name" "add_signal() - removed in somewm 2.0" || return
    assert_contains "$name" "gears.filesystem.mkdir - removed in somewm 2.0" || return
    assert_contains "$name" "menubar.get() - removed in somewm 2.0" || return
    assert_contains "$name" "wibox.layout.ratio:ajust_ratio - removed in somewm 2.0" || return
    assert_contains "$name" "wibox.layout.grid:get_dimension() - removed in somewm 2.0" || return
    assert_contains "$name" "https://somewm.org/docs/2.0/getting-started/upgrading-from-1.4#removed-deprecated-aliases" || return
    pass "$name"
}
test_removed_20_aliases_and_misc

test_removed_21_custom_widget_painters() {
    local name="removed_21_custom_widget_painters"
    local cfg
    cfg=$(write_config "rem_21_paint.lua" 'local base = require("wibox.widget.base")
local w = base.make_widget()
function w:draw() end
function w:layout() end
return w')
    run_check "$cfg"
    assert_exit "$name" 1 || return
    assert_contains "$name" "widget :draw() method - removed in somewm 2.1" || return
    assert_contains "$name" "widget :layout() method - removed in somewm 2.1" || return
    assert_contains "$name" "https://somewm.org/docs/guides/custom-widgets" || return
    pass "$name"
}
test_removed_21_custom_widget_painters

test_removed_21_drawing_and_classes() {
    local name="removed_21_drawing_and_classes"
    local cfg
    cfg=$(write_config "rem_21_cls.lua" 'local awful = require("awful")
local wibox = require("wibox")
local ruled = require("ruled")
local base = require("wibox.widget.base")
local h = wibox.hierarchy.new()
local _lw = base.layout_widget()
local _img = wibox.widget.draw_to_image_surface
local _b = wibox.container.border
awesome.systray()
local tb = wibox.widget.textbox()
local _gh = tb:get_height_for_width(100)
awful.client.shape.update.all()
local _cb = ruled.client.completed_with_payload_callback
awesome.start_animation()
return h, _lw, _img, _b, _gh, _cb')
    run_check "$cfg"
    assert_exit "$name" 2 || return
    assert_contains "$name" "wibox.hierarchy - removed in somewm 2.1" || return
    assert_contains "$name" "wibox.widget.base.layout_widget - removed in somewm 2.1" || return
    assert_contains "$name" "wibox.widget.draw_to_image_surface - removed in somewm 2.1" || return
    assert_contains "$name" "wibox.container.border - removed in somewm 2.1" || return
    assert_contains "$name" "awesome.systray - removed in somewm 2.1" || return
    assert_contains "$name" "textbox:get_height_for_width() - removed in somewm 2.1" || return
    assert_contains "$name" "awful.client.shape - removed in somewm 2.1" || return
    assert_contains "$name" "ruled.client.completed_with_payload_callback - removed in somewm 2.1" || return
    assert_contains "$name" "awesome.start_animation - removed in somewm 2.1" || return
    assert_contains "$name" "https://somewm.org/docs/reference/deviations#removed-apis-and-properties" || return
    assert_contains "$name" "https://somewm.org/docs/guides/animation" || return
    pass "$name"
}
test_removed_21_drawing_and_classes

test_removed_21_properties_and_theme_vars() {
    local name="removed_21_properties_and_theme_vars"
    local cfg
    cfg=$(write_config "rem_21_props.lua" 'local theme = {}
theme.slider_bar_border_width = 2
local opts = { minimum_column_width = 50, ticks_gap = 2, shape_border = true }
local carousel = {}
carousel.scroll_duration = 0.2
return theme, opts, carousel')
    run_check "$cfg"
    assert_exit "$name" 1 || return
    assert_contains "$name" "beautiful.slider_bar_border_width - removed in somewm 2.1" || return
    assert_contains "$name" "grid.minimum_column_width - removed in somewm 2.1" || return
    assert_contains "$name" "progressbar.ticks_gap - removed in somewm 2.1" || return
    assert_contains "$name" "drawin.shape_border - removed in somewm 2.1" || return
    assert_contains "$name" "carousel.scroll_duration - removed in somewm 2.1" || return
    pass "$name"
}
test_removed_21_properties_and_theme_vars

test_changed_warnings() {
    local name="changed_warnings"
    local cfg
    cfg=$(write_config "chg_warn.lua" 'local c = {}
c.shape_bounding = nil
local _i = c.client_shape_input
local s = { clip_directional = false }
local theme = { shadow_clip = false }
local w = { bgimage = function() end }
return c, _i, s, theme, w')
    run_check "$cfg"
    assert_exit "$name" 1 || return
    assert_contains "$name" "shape_bounding - ignored in somewm 2.1" || return
    assert_contains "$name" "client_shape_input - removed in 1.4.3 and always nil" || return
    assert_contains "$name" "shadow clip_directional - ignored since somewm 2.0.1" || return
    assert_contains "$name" "beautiful.shadow_clip - ignored since somewm 2.0.1" || return
    assert_contains "$name" "bgimage function - not drawn in somewm 2.1" || return
    assert_contains "$name" "https://somewm.org/docs/reference/shadows" || return
    assert_contains "$name" "https://somewm.org/docs/guides/wibar-background-image" || return
    pass "$name"
}
test_changed_warnings

test_changed_info() {
    local name="changed_info"
    local cfg
    cfg=$(write_config "chg_info.lua" 'local wibox = require("wibox")
local _la = require("somewm.layout_animation")
local tb = { wrap = "char" }
local t = wibox.container.tile
local r = wibox.container.rotate
local m = wibox.container.mirror
return _la, tb, t, r, m')
    run_check "$cfg"
    # Info findings do not fail the default warning check level.
    assert_exit "$name" 0 || return
    assert_contains "$name" "INFO:" || return
    assert_contains "$name" "textbox wrap = \"char\" - wraps at words in somewm 2.1" || return
    assert_contains "$name" "wibox.container.tile - draws one copy in somewm 2.1" || return
    assert_contains "$name" "wibox.container.rotate - behavior changed in somewm 2.1" || return
    assert_contains "$name" "wibox.container.mirror - behavior changed in somewm 2.1" || return
    assert_contains "$name" "somewm.layout_animation - deprecated in somewm 2.1" || return
    assert_contains "$name" "https://somewm.org/docs/reference/deviations#widget-restrictions" || return
    pass "$name"
}
test_changed_info

# === Group 11: Look-alike Negatives, Sample, and Suppression ===

test_lookalike_naughty_live() {
    local name="lookalike_naughty_live"
    local cfg
    cfg=$(write_config "la_naughty.lua" 'local naughty = require("naughty")
naughty.notification({ message = "hi" })
naughty.suspended = true
naughty.destroy_all_notifications()')
    run_check "$cfg"
    assert_exit "$name" 0 || return
    assert_contains "$name" "No compatibility issues found" || return
    pass "$name"
}
test_lookalike_naughty_live

test_lookalike_request_signals() {
    local name="lookalike_request_signals"
    local cfg
    cfg=$(write_config "la_req_sig.lua" 'client.connect_signal("request::manage", function() end)
client.connect_signal("request::unmanage", function() end)')
    run_check "$cfg"
    assert_exit "$name" 0 || return
    assert_contains "$name" "No compatibility issues found" || return
    pass "$name"
}
test_lookalike_request_signals

test_lookalike_widget_keys_not_methods() {
    local name="lookalike_widget_keys_not_methods"
    local cfg
    cfg=$(write_config "la_keys.lua" 'local wibox = require("wibox")
local opts = {
    fit = true,
    draw = false,
    layout = wibox.layout.fixed.horizontal,
}
return opts')
    run_check "$cfg"
    assert_exit "$name" 0 || return
    assert_contains "$name" "No compatibility issues found" || return
    pass "$name"
}
test_lookalike_widget_keys_not_methods

test_lookalike_shape_and_border_live() {
    local name="lookalike_shape_and_border_live"
    local cfg
    cfg=$(write_config "la_shape.lua" 'local gears = require("gears")
local w = { shape_border_width = 2, shape_border_color = "#ffffff" }
w.shape_border_width = 3
gears.surface.apply_shape_bounding(w, gears.shape.rounded_rect)
return w')
    run_check "$cfg"
    assert_exit "$name" 0 || return
    assert_contains "$name" "No compatibility issues found" || return
    pass "$name"
}
test_lookalike_shape_and_border_live

test_lookalike_rule_source_and_misc() {
    local name="lookalike_rule_source_and_misc"
    local cfg
    cfg=$(write_config "la_misc.lua" 'local awful = require("awful")
local ruled = require("ruled")
local wibox = require("wibox")
local menubar = require("menubar")
ruled.client.add_rule_source("custom", function() end, {}, {"awful.rules"})
local lay = awful.layout.suit.tile
local w = { bgimage = "/tmp/bg.png" }
local h = { get_dimensions = function() return 10, 10 end }
local _w, _h = h:get_dimensions()
local tb = wibox.widget.textbox("hi")
local _pw = tb:get_preferred_size()
local _tw = menubar.utils.compute_text_width("hi")
return lay, w, _w, _h, _pw, _tw')
    run_check "$cfg"
    assert_exit "$name" 0 || return
    assert_contains "$name" "No compatibility issues found" || return
    pass "$name"
}
test_lookalike_rule_source_and_misc

test_lookalike_theme_vars_report_once() {
    local name="lookalike_theme_vars_report_once"
    local cfg
    cfg=$(write_config "la_theme.lua" 'local theme = {}
theme.slider_handle_margins = 4
theme.checkbox_check_border_color = "#ffffff"
return theme')
    run_check "$cfg"
    assert_exit "$name" 1 || return
    assert_contains "$name" "beautiful.slider_handle_margins - removed in somewm 2.1" || return
    assert_not_contains "$name" "slider.handle_margins - removed in somewm 2.1" || return
    assert_contains "$name" "beautiful.checkbox_check_border_color - removed in somewm 2.1" || return
    assert_not_contains "$name" "checkbox.check_border_color - removed in somewm 2.1" || return
    pass "$name"
}
test_lookalike_theme_vars_report_once

test_removed_names_sample() {
    local name="removed_names_sample"
    local cfg
    cfg=$(write_config "sample_removed.lua" 'local awful = require("awful")
local naughty = require("naughty")
local wibox = require("wibox")
local gears = require("gears")
local base = require("wibox.widget.base")
naughty.notify({ text = "hi" })                               -- 1
awful.util.spawn("kitty")                                     -- 2
gears.wallpaper.maximized("x.png")                            -- 3
local w = base.make_widget()
function w:fit(ctx, width, height)                            -- 4
    return base.fit_widget(self, ctx, self.child, width, height)  -- 5
end
client.connect_signal("manage", function(c) end)              -- 6
local b = wibox.container.border                              -- 7')
    run_check "$cfg"
    assert_exit "$name" 2 || return
    assert_contains "$name" "sample_removed.lua:6 - naughty.notify() - removed in somewm 2.0" || return
    assert_contains "$name" "sample_removed.lua:7 - awful.util - removed in somewm 2.0" || return
    assert_contains "$name" "sample_removed.lua:8 - gears.wallpaper - removed in somewm 2.0" || return
    assert_contains "$name" "sample_removed.lua:10 - widget :fit() method - removed in somewm 2.1" || return
    assert_contains "$name" "sample_removed.lua:11 - wibox.widget.base.fit_widget - removed in somewm 2.1" || return
    assert_contains "$name" "sample_removed.lua:13 - client 'manage' signal - removed in somewm 2.0" || return
    assert_contains "$name" "sample_removed.lua:14 - wibox.container.border - removed in somewm 2.1" || return
    pass "$name"
}
test_removed_names_sample

test_removed_comment_and_ignore_report_nothing() {
    local name="removed_comment_and_ignore_report_nothing"
    local cfg
    cfg=$(write_config "rem_ignore.lua" 'local awful = require("awful")
-- naughty.notify({ text = "hi" })
awful.util.spawn("kitty") -- somewm:ignore')
    run_check "$cfg"
    assert_exit "$name" 0 || return
    assert_contains "$name" "No compatibility issues found" || return
    pass "$name"
}
test_removed_comment_and_ignore_report_nothing

test_removed_21_field_form_painters() {
    local name="removed_21_field_form_painters"
    local cfg
    cfg=$(write_config "rem_21_field_paint.lua" 'local wibox = require("wibox")
local widget = wibox.widget.base.make_widget()
widget.fit = function(_, _, w, h) return w, h end
widget.draw = function(_, _, cr, w, h) cr:paint() end

local other = wibox.widget {
    fit = function(_, _, w, h) return w, h end,
    draw = function(_, _, cr, w, h) cr:paint() end,
    layout = wibox.widget.base.make_widget,
}
return widget, other')
    run_check "$cfg"
    assert_exit "$name" 1 || return
    assert_contains "$name" "rem_21_field_paint.lua:3 - widget :fit() method - removed in somewm 2.1" || return
    assert_contains "$name" "rem_21_field_paint.lua:4 - widget :draw() method - removed in somewm 2.1" || return
    assert_contains "$name" "rem_21_field_paint.lua:7 - widget :fit() method - removed in somewm 2.1" || return
    assert_contains "$name" "rem_21_field_paint.lua:8 - widget :draw() method - removed in somewm 2.1" || return
    assert_contains "$name" "https://somewm.org/docs/guides/custom-widgets" || return
    assert_not_contains "$name" "widget :layout() method" || return
    pass "$name"
}
test_removed_21_field_form_painters

test_lookalike_field_form_painters() {
    local name="lookalike_field_form_painters"
    local cfg
    cfg=$(write_config "la_field_paint.lua" 'local obj = {
    outfit = function() end,
    redraw = function() end,
    on_draw = function() end,
    layout = function() end,
}
return obj')
    run_check "$cfg"
    assert_exit "$name" 0 || return
    assert_contains "$name" "No compatibility issues found" || return
    pass "$name"
}
test_lookalike_field_form_painters

# === Group 12: Relative Requires ===

test_relative_require_scanned() {
    local name="relative_require_scanned"
    local cfg
    cfg=$(write_config "rel/rc.lua" 'local lib = require("lib")
return lib')
    write_config "rel/lib/init.lua" 'local sub = require(... .. ".sub")
local other = require((...) .. '\''.other'\'')
return { sub = sub, other = other }' >/dev/null
    write_config "rel/lib/sub.lua" 'local gears = require("gears")
gears.wallpaper.maximized("x.png")' >/dev/null
    write_config "rel/lib/other.lua" 'local awful = require("awful")
-- padding
awful.util.spawn("kitty")' >/dev/null
    run_check "$cfg"
    assert_contains "$name" "rel/lib/sub.lua:2 - gears.wallpaper - removed in somewm 2.0" || return
    assert_contains "$name" "rel/lib/other.lua:3 - awful.util - removed in somewm 2.0" || return
    assert_not_contains "$name" "not found on this system" || return
    pass "$name"
}
test_relative_require_scanned

# The config file was not required under any name, so ... names nothing.
test_relative_require_in_config_skipped() {
    local name="relative_require_in_config_skipped"
    local cfg
    cfg=$(write_config "relself/rc.lua" 'local x = require(... .. ".x")
return x')
    write_config "relself/x.lua" 'local gears = require("gears")
gears.wallpaper.maximized("x.png")' >/dev/null
    run_check "$cfg"
    assert_exit "$name" 0 || return
    assert_contains "$name" "No compatibility issues found" || return
    pass "$name"
}
test_relative_require_in_config_skipped

# A relative name only grows, so the way back up is a plain require.
test_relative_require_cycle_ends() {
    local name="relative_require_cycle_ends"
    local cfg hits
    cfg=$(write_config "relcyc/rc.lua" 'require("cyc")')
    write_config "relcyc/cyc/init.lua" 'local gears = require("gears")
gears.wallpaper.maximized("x.png")
return require(... .. ".peer")' >/dev/null
    write_config "relcyc/cyc/peer.lua" 'local awful = require("awful")
awful.util.spawn("kitty")
return require("cyc")' >/dev/null
    run_check "$cfg"
    hits=$(echo "$CHECK_STDOUT" | grep -c "cyc/init.lua:2 - gears.wallpaper")
    if [ "$hits" -ne 1 ]; then
        fail "$name" "expected 1 cyc/init.lua finding, got $hits"
        return
    fi
    hits=$(echo "$CHECK_STDOUT" | grep -c "cyc/peer.lua:2 - awful.util")
    if [ "$hits" -ne 1 ]; then
        fail "$name" "expected 1 cyc/peer.lua finding, got $hits"
        return
    fi
    pass "$name"
}
test_relative_require_cycle_ends

# The walk used to record at most 100 files and scan any later file again on
# every path that reached it. Missing modules are not deduplicated, so tail.lua
# shows the second scan.
test_many_modules_each_reported_once() {
    local name="many_modules_each_reported_once"
    local cfg i requires="" hits
    for i in $(seq 1 120); do
        requires="${requires}require(... .. \".m$i\")
"
        write_config "relmany/many/m$i.lua" 'gears.wallpaper.maximized("x.png")' >/dev/null
    done
    requires="${requires}require(... .. \".tail\")
require(... .. \".tail\")"
    write_config "relmany/many/tail.lua" 'require("absent_module_xyz")' >/dev/null
    write_config "relmany/many/init.lua" "$requires" >/dev/null
    cfg=$(write_config "relmany/rc.lua" 'require("many")')
    run_check "$cfg"
    hits=$(echo "$CHECK_STDOUT" | grep -E "many/m[0-9]+\.lua:1 - gears.wallpaper" | sort -u | wc -l)
    if [ "$hits" -ne 120 ]; then
        fail "$name" "expected 120 modules reported, got $hits"
        return
    fi
    hits=$(echo "$CHECK_STDOUT" | grep -cE "many/m[0-9]+\.lua:1 - gears.wallpaper")
    if [ "$hits" -ne 120 ]; then
        fail "$name" "expected 120 findings, got $hits"
        return
    fi
    hits=$(echo "$CHECK_STDOUT" | grep -c "absent_module_xyz")
    if [ "$hits" -ne 1 ]; then
        fail "$name" "expected tail.lua scanned once, got $hits reports"
        return
    fi
    pass "$name"
}
test_many_modules_each_reported_once

test_relative_require_outside_config_not_scanned() {
    local name="relative_require_outside_config_not_scanned"
    local cfg
    cfg=$(write_config "relout/rc.lua" 'require("outlib")')
    write_config "relout/outlib/init.lua" 'return require(... .. ".ext")' >/dev/null
    write_config "relout_lib/outlib/ext.lua" 'gears.wallpaper.maximized("x.png")' >/dev/null
    LUA_PATH="$TMP_DIR/relout_lib/?.lua;;" run_check "$cfg"
    assert_exit "$name" 0 || return
    assert_contains "$name" "No compatibility issues found" || return
    pass "$name"
}
test_relative_require_outside_config_not_scanned

# === Summary ===

echo ""
if [ $fail_count -eq 0 ]; then
    echo "PASS"
else
    echo "FAIL"
fi
printf "ok\t%d tests\t%d passed\t%d failed\n" "$test_count" "$pass_count" "$fail_count"
[ $fail_count -gt 0 ] && exit 1
exit 0
