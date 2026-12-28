project(
  'somewm',
  'c',
  version: '1.4.7',
  license: 'GPL-3.0-or-later',
  default_options: [
    'c_std=gnu11',
    'warning_level=2',
    'werror=true',
    # Vendored code is not ours to keep warning-clean, and wlroots 0.19.3 is old enough
    # that newer compilers flag it. Subproject-scoped overrides are the only form that
    # cascades to nested subprojects; subproject() default_options does not. Entries for
    # subprojects that never get configured are ignored, so this lists everything wlroots
    # can pull in: its own wraps, plus libdisplay-info's transitive v4l-utils.
    'wlroots-0.19:werror=false',
    'wlroots-0.20:werror=false',
    'wayland:werror=false',
    'wayland-protocols:werror=false',
    'libdrm:werror=false',
    'libxkbcommon:werror=false',
    'pixman:werror=false',
    'seatd:werror=false',
    'libliftoff:werror=false',
    'libdisplay-info:werror=false',
    'v4l-utils:werror=false',
  ],
)

# Get version info from git if available
git = find_program('git', required: false)
if git.found()
  version_result = run_command(git, 'describe', '--tags', '--dirty', check: false)
  if version_result.returncode() == 0
    version = version_result.stdout().strip()
  else
    version = meson.project_version()
  endif

  date_result = run_command(git, 'log', '-1', '--format=%cs', check: false)
  if date_result.returncode() == 0
    commit_date = date_result.stdout().strip()
  else
    commit_date = 'unknown'
  endif
else
  version = meson.project_version()
  commit_date = 'unknown'
endif

cc = meson.get_compiler('c')

# Math library (for round(), etc.)
m_dep = cc.find_library('m', required: false)

# ==============================================================================
# Options
# ==============================================================================

xwayland_option = get_option('xwayland')

# ==============================================================================
# Dependencies
# ==============================================================================

# Core dependencies
wayland_server = dependency('wayland-server')
wayland_protocols = dependency('wayland-protocols')
xkbcommon = dependency('xkbcommon')
libinput = dependency('libinput')
# Check for 3-finger drag support (libinput 1.27+)
have_3fg_drag = cc.has_function('libinput_device_config_3fg_drag_get_finger_count',
                                 dependencies: libinput)
libdrm = dependency('libdrm')
# backtrace() is in glibc; musl and the BSDs need libexecinfo, else none
execinfo_dep = cc.find_library('execinfo', required: false)
have_execinfo = cc.has_function('backtrace_symbols_fd', prefix: '#include <execinfo.h>',
                                dependencies: execinfo_dep)
# Not linked directly; wlroots pulls it in. Probed only so the wlroots version choice
# below can read its version, so not required: with no pixman-1.pc at all, wlroots
# resolves pixman through its own wrap and the floor below stops applying.
pixman = dependency('pixman-1', required: false)
dbus = dependency('dbus-1')
glib = dependency('glib-2.0')
gio = dependency('gio-2.0')

# Cairo and Pango for widget rendering
cairo = dependency('cairo')
cairo_xlib = dependency('cairo-xlib')
pangocairo = dependency('pangocairo')
gdk_pixbuf = dependency('gdk-pixbuf-2.0')

# Xwayland dependencies (optional)
if xwayland_option.enabled() or xwayland_option.auto()
  xcb = dependency('xcb', required: xwayland_option)
  xcb_icccm = dependency('xcb-icccm', required: xwayland_option)
  have_xwayland = xcb.found() and xcb_icccm.found()
else
  have_xwayland = false
endif

# Lua detection - honor -Dlua_pkg=<name> if set, otherwise:
# LuaJIT preferred, then 5.5 > 5.4 > 5.3 > 5.2 > 5.1
lua_pkg_override = get_option('lua_pkg')
if lua_pkg_override != ''
  lua_dep = dependency(lua_pkg_override, required: true)
else
  lua_dep = dependency('luajit', required: false)
  foreach pkg : ['lua5.5', 'lua-5.5', 'lua5.4', 'lua-5.4', 'lua5.3', 'lua-5.3', 'lua5.2', 'lua-5.2', 'lua5.1', 'lua-5.1']
    if not lua_dep.found()
      lua_dep = dependency(pkg, required: false)
    endif
  endforeach
  if not lua_dep.found()
    lua_dep = dependency('lua', required: true)
  endif
endif

# LGI detection - compile and run lgi-check.c to verify lgi is installed
# This approach only requires the Lua library, not the interpreter executable
lgi_check_result = cc.run(files('lgi-check.c'), dependencies: [lua_dep], name: 'LGI check')
if lgi_check_result.returncode() != 0
  error('LGI (Lua GObject Introspection) not found for ' + lua_dep.name() + '.\n' +
        lgi_check_result.stderr() + '\n' +
        'Install the matching lgi package:\n' +
        '  Arch Linux: sudo pacman -S lua-lgi (Lua 5.4) or lua51-lgi (LuaJIT)\n' +
        '  Debian/Ubuntu: sudo apt install lua-lgi\n' +
        '  Fedora: sudo dnf install lua-lgi')
endif
# Parse lgi version from output (format: "Found lgi X.Y.Z")
lgi_output = lgi_check_result.stdout().strip()
lgi_version = lgi_output.split('Found lgi ')[-1].split('\n')[0]
message('Found LGI version: ' + lgi_version)

# wlroots 0.19 or 0.20. wlroots 0.20 raises floors that stable distros do not meet yet
# (Debian 13 ships wayland-server 1.23.1, libdrm 2.4.124, xkbcommon 1.7.0, pixman 0.44),
# so fall back to 0.19 there rather than failing to configure.
#
# Mirrors what wlroots 0.20 asks of its own dependencies: meson.build for wayland-server,
# libdrm and xkbcommon, protocol/meson.build for wayland-protocols, render/pixman for
# pixman. All of these have a wrap fallback upstream except render/pixman's stricter
# >=0.46.0, which has none and so hard-fails; the rest merely make wlroots source-build a
# core system library, which is worth avoiding too. Hence all of them are listed.
wlroots_020_floors = {
  # name: [minimum, installed]
  'wayland-server': ['>=1.24.0', wayland_server.version()],
  'libdrm': ['>=2.4.129', libdrm.version()],
  'xkbcommon': ['>=1.8.0', xkbcommon.version()],
  'wayland-protocols': ['>=1.47', wayland_protocols.version()],
}
if pixman.found()
  wlroots_020_floors += {'pixman-1': ['>=0.46.0', pixman.version()]}
endif

wlroots_020_unmet = []
foreach name, floor : wlroots_020_floors
  if not floor[1].version_compare(floor[0])
    wlroots_020_unmet += name + ' ' + floor[1] + ' (need ' + floor[0] + ')'
  endif
endforeach

# An installed wlroots 0.20 met those floors when it was built, so it outranks the probe:
# a distro that backports 0.20 onto older deps should still get 0.20.
wlroots_020 = dependency('wlroots-0.20', version: '>=0.20.0', static: false,
                         required: false, allow_fallback: false)

wlroots_version = get_option('wlroots_version')
if wlroots_version == 'auto'
  if wlroots_020.found() or wlroots_020_unmet.length() == 0
    wlroots_version = '0.20'
  else
    wlroots_version = '0.19'
    message('Selecting wlroots 0.19, too old for 0.20: ' + ', '.join(wlroots_020_unmet))
  endif
elif wlroots_version == '0.20' and not wlroots_020.found() and wlroots_020_unmet.length() != 0
  error('wlroots 0.20 requires newer dependencies than this system has: '
    + ', '.join(wlroots_020_unmet)
    + '. Use -Dwlroots_version=0.19 or upgrade them.')
endif

if wlroots_version == '0.20'
  wlroots = wlroots_020
else
  wlroots = dependency('wlroots-0.19', version: '>=0.19.3', static: false,
                       required: false, allow_fallback: false)
endif

if not wlroots.found()
  message('System wlroots ' + wlroots_version + ' not found, building from subproject...')

  wlroots_options = [
    'examples=false',
    'default_library=static',
  ]
  if have_xwayland
    wlroots_options += 'xwayland=enabled'
  else
    wlroots_options += 'xwayland=disabled'
  endif

  # One wrap per version: subprojects/wlroots-<version>.wrap, checked out into a
  # matching directory. Adding a version is a new wrap plus a meson_options.txt choice.
  wlroots_proj = subproject('wlroots-' + wlroots_version, default_options: wlroots_options)
  wlroots = wlroots_proj.get_variable('wlroots')
endif

# The Debian CI job greps this line to prove `auto` picks 0.19 there; keep the wording.
message('Using wlroots version: ' + wlroots_version)

# PAM authentication (optional, for lock screen)
pam_option = get_option('pam')
# There are three cases: If pam_option is disabled, we do not look for and do
# not build against PAM. If pam_option is enabled, we require PAM to the found.
# If pam_option is auto, we opportunistically enable it if found.
have_pam = false
if not pam_option.disabled()
  pam_dep = dependency('pam', required: false)
  if not pam_dep.found()
    # Some distributions (e.g., Debian) do not ship PAM with pkg-config/cmake
    # files. Do a fallback scan.
    pam_cc = meson.get_compiler('c')
    pam_lib = pam_cc.find_library('pam', required: false)
    if pam_lib.found() and pam_cc.has_header('security/pam_appl.h')
      pam_dep = pam_lib
    endif
  endif
  have_pam = pam_dep.found()
endif
if pam_option.enabled() and not pam_dep.found()
  error('PAM was requested (-Dpam=enabled) but libpam could not be found (checked pkgconfig, cmake, and a plain library search)')
endif
if have_pam
  message('PAM authentication enabled')
else
  message('PAM authentication disabled (lock screen will require external auth)')
endif

# ==============================================================================
# Wayland Protocol Generation
# ==============================================================================

wayland_scanner = find_program('wayland-scanner')
wayland_protocols_dir = wayland_protocols.get_variable('pkgdatadir')

# Protocol files to generate
protocols = [
  # From wayland-protocols
  [wayland_protocols_dir / 'staging/cursor-shape/cursor-shape-v1.xml', 'enum-header'],
  [wayland_protocols_dir / 'unstable/pointer-constraints/pointer-constraints-unstable-v1.xml', 'enum-header'],
  [wayland_protocols_dir / 'stable/xdg-shell/xdg-shell.xml', 'server-header'],
  [wayland_protocols_dir / 'stable/tablet/tablet-v2.xml', 'server-header'],
  [wayland_protocols_dir / 'staging/ext-image-copy-capture/ext-image-copy-capture-v1.xml', 'server-header'],
  # Local protocols
  ['protocols/wlr-layer-shell-unstable-v1.xml', 'enum-header'],
  ['protocols/wlr-output-power-management-unstable-v1.xml', 'server-header'],
]

protocol_headers = []
foreach p : protocols
  xml_file = p[0]
  header_type = p[1]

  # Get base name for output file
  if xml_file.startswith(wayland_protocols_dir)
    # External protocol - extract just the filename
    parts = xml_file.split('/')
    base_name = parts[parts.length() - 1].replace('.xml', '')
  else
    # Local protocol
    base_name = xml_file.split('/')[-1].replace('.xml', '')
  endif

  output_name = base_name + '-protocol.h'

  protocol_headers += custom_target(
    output_name,
    input: xml_file,
    output: output_name,
    command: [wayland_scanner, header_type, '@INPUT@', '@OUTPUT@'],
  )
endforeach

# Client protocol headers for test utilities
wayland_client = dependency('wayland-client')

layer_shell_client_header = custom_target(
  'wlr-layer-shell-unstable-v1-client-protocol.h',
  input: 'protocols/wlr-layer-shell-unstable-v1.xml',
  output: 'wlr-layer-shell-unstable-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)

layer_shell_client_code = custom_target(
  'wlr-layer-shell-unstable-v1-client-protocol.c',
  input: 'protocols/wlr-layer-shell-unstable-v1.xml',
  output: 'wlr-layer-shell-unstable-v1-client-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

# xdg-shell client protocol (header + code) for test clients
xdg_shell_client_header = custom_target(
  'xdg-shell-client-protocol.h',
  input: wayland_protocols_dir / 'stable/xdg-shell/xdg-shell.xml',
  output: 'xdg-shell-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)

xdg_shell_client_code = custom_target(
  'xdg-shell-client-protocol.c',
  input: wayland_protocols_dir / 'stable/xdg-shell/xdg-shell.xml',
  output: 'xdg-shell-client-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

# linux-dmabuf-v1 client protocol (header + code) for the DMA-BUF test client
linux_dmabuf_client_header = custom_target(
  'linux-dmabuf-v1-client-protocol.h',
  input: wayland_protocols_dir / 'stable/linux-dmabuf/linux-dmabuf-v1.xml',
  output: 'linux-dmabuf-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)

linux_dmabuf_client_code = custom_target(
  'linux-dmabuf-v1-client-protocol.c',
  input: wayland_protocols_dir / 'stable/linux-dmabuf/linux-dmabuf-v1.xml',
  output: 'linux-dmabuf-v1-client-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

# keyboard-shortcuts-inhibit-v1 client protocol: somewm binds this as a client
# of the outer Wayland compositor when running nested, so Mod4 combos pass
# through to the test instance.
keyboard_shortcuts_inhibit_client_header = custom_target(
  'keyboard-shortcuts-inhibit-unstable-v1-client-protocol.h',
  input: wayland_protocols_dir / 'unstable/keyboard-shortcuts-inhibit/keyboard-shortcuts-inhibit-unstable-v1.xml',
  output: 'keyboard-shortcuts-inhibit-unstable-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)

keyboard_shortcuts_inhibit_client_code = custom_target(
  'keyboard-shortcuts-inhibit-unstable-v1-client-protocol.c',
  input: wayland_protocols_dir / 'unstable/keyboard-shortcuts-inhibit/keyboard-shortcuts-inhibit-unstable-v1.xml',
  output: 'keyboard-shortcuts-inhibit-unstable-v1-client-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

# wlr-virtual-pointer client protocol (header + code) for the input-injection
# test client
virtual_pointer_client_header = custom_target(
  'wlr-virtual-pointer-unstable-v1-client-protocol.h',
  input: 'protocols/wlr-virtual-pointer-unstable-v1.xml',
  output: 'wlr-virtual-pointer-unstable-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)

virtual_pointer_client_code = custom_target(
  'wlr-virtual-pointer-unstable-v1-client-protocol.c',
  input: 'protocols/wlr-virtual-pointer-unstable-v1.xml',
  output: 'wlr-virtual-pointer-unstable-v1-client-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

virtual_keyboard_client_header = custom_target(
  'virtual-keyboard-unstable-v1-client-protocol.h',
  input: 'protocols/virtual-keyboard-unstable-v1.xml',
  output: 'virtual-keyboard-unstable-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)

virtual_keyboard_client_code = custom_target(
  'virtual-keyboard-unstable-v1-client-protocol.c',
  input: 'protocols/virtual-keyboard-unstable-v1.xml',
  output: 'virtual-keyboard-unstable-v1-client-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

# idle-inhibit client protocol (header + code) for the idle-inhibitor test client
idle_inhibit_client_header = custom_target(
  'idle-inhibit-unstable-v1-client-protocol.h',
  input: wayland_protocols_dir / 'unstable/idle-inhibit/idle-inhibit-unstable-v1.xml',
  output: 'idle-inhibit-unstable-v1-client-protocol.h',
  command: [wayland_scanner, 'client-header', '@INPUT@', '@OUTPUT@'],
)

idle_inhibit_client_code = custom_target(
  'idle-inhibit-unstable-v1-client-protocol.c',
  input: wayland_protocols_dir / 'unstable/idle-inhibit/idle-inhibit-unstable-v1.xml',
  output: 'idle-inhibit-unstable-v1-client-protocol.c',
  command: [wayland_scanner, 'private-code', '@INPUT@', '@OUTPUT@'],
)

# ==============================================================================
# Compiler Flags
# ==============================================================================

add_project_arguments(
  '-DWLR_USE_UNSTABLE',
  '-D_POSIX_C_SOURCE=200809L',
  '-DVERSION="' + version + '"',
  '-DCOMMIT_DATE="' + commit_date + '"',
  '-DDATADIR="' + get_option('prefix') / get_option('datadir') + '"',
  '-DSYSCONFDIR="' + get_option('sysconfdir') + '"',
  '-DSOMEWM_LIBDIR="' + get_option('prefix') / get_option('libdir') + '"',
  '-DWLROOTS_VERSION="' + wlroots_version + '"',
  '-DLGI_VERSION="' + lgi_version + '"',
  '-DWITH_DBUS',
  language: 'c',
)

if have_xwayland
  add_project_arguments('-DXWAYLAND', language: 'c')
endif

if have_3fg_drag
  add_project_arguments('-DHAVE_LIBINPUT_3FG_DRAG', language: 'c')
endif

if have_pam
  add_project_arguments('-DHAVE_PAM', language: 'c')
endif

if have_execinfo
  add_project_arguments('-DHAVE_EXECINFO', language: 'c')
endif

if get_option('test_pam')
  add_project_arguments('-DTEST_PAM', language: 'c')
endif

if get_option('bench')
  add_project_arguments('-DSOMEWM_BENCH', language: 'c')
endif

# Development flags
add_project_arguments(
  '-Wno-unused-parameter',
  '-Wshadow',
  '-Wunused-macros',
  '-Wstringop-truncation',
  '-Wformat-truncation',
  # Note: -Wfloat-conversion omitted because dbus.c needs it disabled
  language: 'c',
)

# ==============================================================================
# Source Files
# ==============================================================================

somewm_sources = [
  'somewm.c',
  'somewm_api.c',
  'ipc.c',
  'color.c',
  'draw.c',
  'stack.c',
  'banning.c',
  'ewmh.c',
  'event.c',
  'xkb.c',
  'systray.c',
  'shadow.c',
  'strut.c',
  'property.c',
  'dbus.c',
  'luaa.c',
  'root.c',
  'mouse.c',
  'spawn.c',
  'keygrabber.c',
  'mousegrabber.c',
  'gesture.c',
  'animation.c',
  'selection.c',
  'pam_auth.c',
  'sd_notify.c',
  'nested_inhibitor.c',
  # Common
  'common/luaclass.c',
  'common/luaobject.c',
  'common/lualib.c',
  'common/buffer.c',
  'common/util.c',
  # Objects
  'objects/window.c',
  'objects/tag.c',
  'objects/client.c',
  'objects/screen.c',
  'objects/output.c',
  'objects/drawable.c',
  'objects/drawin.c',
  'objects/layer_surface.c',
  'objects/signal.c',
  'objects/key.c',
  'objects/keybinding.c',
  # objects/awesome.c merged into luaa.c
  'objects/button.c',
  'objects/wibox.c',
  'objects/ipc.c',
  'objects/selection_getter.c',
  'objects/selection_acquire.c',
  'objects/selection_transfer.c',
  'objects/selection_watcher.c',
  'objects/systray.c',
]

# ==============================================================================
# Build Targets
# ==============================================================================

all_deps = [
  wayland_server,
  wayland_client,
  xkbcommon,
  libinput,
  libdrm,
  dbus,
  glib,
  gio,
  cairo,
  cairo_xlib,
  pangocairo,
  gdk_pixbuf,
  lua_dep,
  wlroots,
  m_dep,
  execinfo_dep,
]

if have_xwayland
  all_deps += [xcb, xcb_icccm]
endif

if have_pam
  all_deps += [pam_dep]
endif

somewm_exe = executable(
  'somewm',
  somewm_sources,
  protocol_headers,
  keyboard_shortcuts_inhibit_client_header,
  keyboard_shortcuts_inhibit_client_code,
  dependencies: all_deps,
  include_directories: include_directories('.'),
  install: true,
)

# Lgi closure guard for hot-reload safety (LD_PRELOAD)
libffi = dependency('libffi')
lgi_guard = shared_library(
  'lgi_closure_guard',
  'lgi_closure_guard.c',
  dependencies: [glib, libffi, lua_dep],
  override_options: ['b_sanitize=none'],
  link_args: ['-Wl,--version-script,' + meson.current_source_dir() / 'lgi_closure_guard.map'],
  install: true,
  install_dir: get_option('libdir'),
)

somewm_client = executable(
  'somewm-client',
  'somewm-client.c',
  'test_orchestrator.c',
  install: true,
)

test_sd_notify = executable(
  'test-sd-notify',
  ['tests/test-sd-notify.c', 'sd_notify.c'],
  include_directories: include_directories('.'),
  override_options: ['b_ndebug=false'],
  install: false,
)
test('sd-notify', test_sd_notify, suite: 'unit')

# Test layer-shell client for deterministic integration tests
test_layer_client = executable(
  'test-layer-client',
  ['tests/test-layer-client.c', layer_shell_client_code, xdg_shell_client_code,
   keyboard_shortcuts_inhibit_client_code],
  layer_shell_client_header, keyboard_shortcuts_inhibit_client_header,
  dependencies: [wayland_client],
  install: false,
)

# Test XDG transient client for stacking regression tests (issue #276)
test_transient_client = executable(
  'test-transient-client',
  ['tests/test-transient-client.c', xdg_shell_client_code],
  xdg_shell_client_header,
  dependencies: [wayland_client],
  install: false,
)

# Test XDG client that sends maximize, minimize and unmap requests on signals
test_csd_state_client = executable(
  'test-csd-state-client',
  ['tests/test-csd-state-client.c', xdg_shell_client_code],
  xdg_shell_client_header,
  dependencies: [wayland_client],
  install: false,
)

# Test XDG client that opens a real xdg_popup, for hit-testing regressions
test_popup_client = executable(
  'test-popup-client',
  ['tests/test-popup-client.c', xdg_shell_client_code],
  xdg_shell_client_header,
  dependencies: [wayland_client],
  install: false,
)

# Test XDG fullscreen client for fullscreen protocol tests
test_fullscreen_client = executable(
  'test-fullscreen-client',
  ['tests/test-fullscreen-client.c', xdg_shell_client_code],
  xdg_shell_client_header,
  dependencies: [wayland_client],
  install: false,
)

# Test client that creates an idle inhibitor and destroys it in either order
# (inhibitor first while staying mapped, or surface first)
test_idle_inhibit_client = executable(
  'test-idle-inhibit-client',
  ['tests/test-idle-inhibit-client.c', xdg_shell_client_code, idle_inhibit_client_code],
  [xdg_shell_client_header, idle_inhibit_client_header],
  dependencies: [wayland_client],
  install: false,
)

# Test client that disconnects right after the mapping commit. Reproducer for
# the wl_display_flush_clients re-entrance crash inside mapnotify.
test_disconnect_mid_map_client = executable(
  'test-disconnect-mid-map-client',
  ['tests/test-disconnect-mid-map-client.c', xdg_shell_client_code],
  xdg_shell_client_header,
  dependencies: [wayland_client],
  install: false,
)

# Test XDG client that renders a 4-quadrant pattern at the preferred buffer
# scale, used by test-client-content-pattern.lua to verify HiDPI c.content.
test_content_pattern_client = executable(
  'test-content-pattern-client',
  ['tests/test-content-pattern-client.c', xdg_shell_client_code],
  xdg_shell_client_header,
  dependencies: [wayland_client],
  install: false,
)

# Test XDG toplevel client that logs decoded wl_pointer events to a marker file.
# Used by test-titlebar-pointer-leak.lua to assert no pointer events leak to the
# client while the cursor is over its titlebar.
test_pointer_logger = executable(
  'test-pointer-logger',
  ['tests/test-pointer-logger.c', xdg_shell_client_code],
  xdg_shell_client_header,
  dependencies: [wayland_client],
  install: false,
)

# DMA-BUF test client (gbm + zwp_linux_dmabuf_v1) for the GPU readback path
# in c.content. Used by test-client-content-dmabuf.lua. Only built when gbm
# is available; the Lua test skips itself otherwise.
gbm_dep = dependency('gbm', required: false)
if gbm_dep.found()
  test_dmabuf_pattern_client = executable(
    'test-dmabuf-pattern-client',
    [
      'tests/test-dmabuf-pattern-client.c',
      xdg_shell_client_code,
      linux_dmabuf_client_code,
    ],
    [xdg_shell_client_header, linux_dmabuf_client_header],
    dependencies: [wayland_client, gbm_dep],
    install: false,
  )
endif

# Test client that injects pointer motion and clicks through
# zwlr_virtual_pointer_v1, driving the compositor's real buttonpress() path
# (root.fake_input bypasses it). Used by test-xwayland-pointer-grab-click.lua.
test_virtual_pointer_client = executable(
  'test-virtual-pointer-client',
  ['tests/test-virtual-pointer-client.c', virtual_pointer_client_code],
  virtual_pointer_client_header,
  dependencies: [wayland_client],
  install: false,
)

# Presses one key combo through zwp_virtual_keyboard_v1, so it reaches
# keybinding() (root.fake_input bypasses it).
test_virtual_keyboard_client = executable(
  'test-virtual-keyboard-client',
  ['tests/test-virtual-keyboard-client.c', virtual_keyboard_client_code],
  virtual_keyboard_client_header,
  dependencies: [wayland_client, xkbcommon],
  install: false,
)

# X11 client that grabs the pointer like a game (confined grab, blank cursor)
# and logs focus/button events to a marker file. Used by
# test-xwayland-pointer-grab-click.lua.
if have_xwayland
  test_x11_grab_client = executable(
    'test-x11-grab-client',
    'tests/test-x11-grab-client.c',
    dependencies: [xcb],
    install: false,
  )
endif
# ==============================================================================
# Install Data
# ==============================================================================

# Man page
install_man('somewm.1')

# Desktop file (Exec varies depending on systemd session wrapper)
somewm_desktop_exec = 'somewm'

# Lua libraries
install_subdir(
  'lua',
  install_dir: get_option('datadir') / 'somewm',
)

# Themes
install_subdir(
  'themes',
  install_dir: get_option('datadir') / 'somewm',
)

# Icons
install_subdir(
  'icons',
  install_dir: get_option('datadir') / 'somewm',
)

# Default config
install_data(
  'somewmrc.lua',
  install_dir: get_option('datadir') / 'somewm',
)

install_data(
  'somewm.portal',
  install_dir: get_option('datadir') / 'xdg-desktop-portal/portals'
)

install_data(
  'somewm-portals.conf',
  install_dir: get_option('datadir') / 'xdg-desktop-portal'
)

install_data(
  'somewmrc.lua',
  rename: 'rc.lua',
  install_dir: get_option('sysconfdir') / 'xdg/somewm',
)

# Systemd session integration (optional)
if get_option('systemd').allowed()
  systemd_dep = dependency('systemd', required: get_option('systemd'))
  have_systemd = systemd_dep.found()

  if have_systemd
    systemd_user_unit_dir = systemd_dep.get_variable('systemduserunitdir')

    configure_file(
      input: 'contrib/systemd/somewm.service.in',
      output: 'somewm.service',
      configuration: { 'bindir': get_option('prefix') / get_option('bindir') },
      install: true,
      install_dir: systemd_user_unit_dir,
    )

    install_data(
      'contrib/systemd/somewm-shutdown.target',
      install_dir: systemd_user_unit_dir,
    )

    install_data(
      'contrib/systemd/somewm-session.sh',
      rename: 'somewm-session',
      install_dir: get_option('bindir'),
      install_mode: 'rwxr-xr-x',
    )

    somewm_desktop_exec = 'somewm-session'
  endif
else
  have_systemd = false
endif

configure_file(
  input: 'somewm.desktop.in',
  output: 'somewm.desktop',
  configuration: { 'exec': somewm_desktop_exec },
  install: true,
  install_dir: get_option('datadir') / 'wayland-sessions',
)

# ==============================================================================
# Summary
# ==============================================================================

summary({
  'Version': version,
  'wlroots': wlroots_version + (wlroots.type_name() == 'internal' ? ' (subproject)' : ' (system)'),
  'Lua': lua_dep.name() + ' ' + lua_dep.version(),
  'LGI': lgi_version,
  'Xwayland': have_xwayland,
  'Systemd': have_systemd,
}, section: 'Configuration')
