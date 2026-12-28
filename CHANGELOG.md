# Changelog

All notable changes to somewm will be documented in this file.

## [Unreleased]

## [1.4.8] - 2026-12-28

Patch release. 31 commits since 1.4.7: keyboard shortcut inhibition,
layer-surface pointer constraints, monitor-unplug crash fix, systemd session
readiness, hot-reload and LGI stability, and AwesomeWM library fixes. No API
changes; existing rc.lua configs run unchanged.

### Added

- Keyboard shortcut inhibition (`zwp_keyboard_shortcuts_inhibit_manager_v1`).
  While the focused surface holds an active inhibitor, compositor Lua
  keybindings pass through to clients such as `lan-mouse`, VM viewers, remote
  desktop apps, and nested compositors. `Ctrl-Alt-Backspace`, `Ctrl-Alt-F<n>`,
  and active keygrabbers keep working.

### Fixed

- XDG autostart apps launched by the systemd user session now wait until
  `WAYLAND_DISPLAY` and `DISPLAY` are exported, instead of failing at
  login with "cannot open display".
- Setting `output.scale` from an `output` `removed` signal handler no longer
  crashes or hangs somewm on monitor unplug and replug.
- somewm no longer claims `org.freedesktop.Notifications` when `rc.lua`
  does not load `naughty`. Before, `awful.ipc` eagerly required `naughty`
  on startup, blocking external daemons such as `mako` and `dunst`.
- Key repeat is canceled across hot reloads and keymap swaps, so a held key
  binding from the old Lua state does not keep firing into the new state.
- `somewm-client --help` and `-h` print usage instead of running commands or
  connecting to the compositor.
- somewm no longer crashes on exit when XWayland failed to start.
- Pending async systray D-Bus calls are canceled on exit so in-flight replies
  drain before the Lua state closes.
- Withdrawn XWayland windows (such as apps minimized to the tray) survive hot
  reloads and can be reopened afterward.
- `liblgi_closure_guard.so` copies each wrapped closure's libffi call
  interface so stale LGI callbacks from a closed Lua state are dropped safely
  during hot reload.
- Pointer constraints on layer surfaces are enforced and activated when a
  layer surface receives keyboard focus, fixing `lan-mouse` edge capture.
- Layer surfaces drop keyboard focus and exclusive focus when their keyboard
  interactivity changes back to `none`.
- Root mouse button and scroll bindings only fire over the desktop, not over
  other layer surfaces or unfocused X11 popups.
- Pointer button releases handled by a wibox or root binding are always
  forwarded to the seat, preventing stuck buttons and broken drags.
- `wibox.widget.systray` stacks icons vertically when `horizontal = false` is
  set after creation.
- `awful.spawn.easy_async` accumulates output in linear time instead of O(n^2)
  string concatenation.
- `beautiful.gtk.get_theme_variables()` returns the colors of the active GTK
  theme, so the stock gtk theme matches it. It returned Adwaita colors for
  every theme.
- A hot reload reports only its own config errors and X11 warnings.
  Before, once a reload had failed, every later reload showed that error
  again, even after the config was fixed.
- `selection.watcher`, `selection.acquire` and `selection.getter` deliver
  their signals (`selection_changed`, `request`, `release`, `data`,
  `data_end`). None of them reached a config before.
- Unplugging a monitor repeatedly no longer grows
  `awful.permissions.saved_tags`. Each removal replaces that output's
  saved tags.
- A config that scans `.desktop` files at startup, or uses lgi's
  `Gio.Async`, no longer ends the session at random with
  `attempt to call a number value` under LuaJIT.
- A focused window moved to another screen with `c:move_to_screen()`
  keeps the focus. Before, a window already on that screen took the
  focus and the moved window was marked urgent.
- Logging in through a display manager works again after a login
  session ended without stopping somewm. Before, each login failed with
  "A somewm session is already running." until the user manager
  stopped.
- A declarative widget with both a shorthand and a single-side property,
  such as `{ margins = 10, top = 30 }`, always applies the single side
  last. Before, the result changed from run to run.
- `awful.widget.button` accepts every image type that
  `wibox.widget.imagebox` supports.
- `awful.util.geticonpath` checks the sized icon directory before the
  directory root.
- The menubar finds icons in `256x256` directories.

## [1.4.7] - 2026-10-28

Patch release. 20 commits since 1.4.6: a hit-test crash on shaped wiboxes,
layer-shell placement after a keyboard screen switch, X11 focus on click,
screen sharing. No API changes; existing rc.lua configs run unchanged.

### Fixed

- Pointer motion into the transparent part of a shaped wibox, such as the
  corner of a rounded popup, no longer crashes somewm. The hit test read a
  drawable as a drawin and dereferenced past its allocation.
- Layer-shell clients without an output, such as rofi, open on the screen
  selected with awful.screen.focus_bydirection or awful.screen.focus_relative,
  not the screen the cursor last moved on.
- root.size_mm() returns the physical size of the root window from the average
  pixel density of the outputs instead of a density weighted by pixel count
  that scaled with resolution. Configs that derive DPI from it when Xft.dpi is
  unset got a wrong value on every multi-output setup.
- A Wayland window that hides by dropping its buffer and shows again is
  configured, maps and is managed again, as a new client object, as AwesomeWM does
  for a window withdrawn and mapped again. Before, it waited for a configure
  that never came and never showed again.
- awesome._active_modifiers reports current keyboard modifiers, including
  root.fake_input presses, so awful.keyboard can release held modifiers.
- A click on an X11 client that already has focus no longer sends it FocusOut
  then FocusIn. Steam context menus closed on the click that should have
  chosen an item, and fullscreen games such as Terraria left and re-entered
  fullscreen on every click.
- wibox.widget.textbox keeps its last applied font when setting a font fails, so a rejected name can be retried.
- Systray registrations share one pending property fetch per item, preventing duplicate icons after a reload and allowing retries when the fetch fails.
- Surface unit tests select Gdk 3.0 explicitly so systems with Gdk 4 installed use the pixel comparison API they require.
- client.icon rejects LGI surface records and other non-pointer values with a Lua type error instead of interpreting userdata storage as a Cairo surface. Assign awesome.load_image() or a Cairo surface's _native pointer instead.
- Drawable shared-memory buffers retain their allocation length and use it when unmapping, keeping allocation and teardown sizes paired.
- The XWayland readiness test starts an X client and checks the ready signal and property instead of reporting success when lazy startup has not occurred.
- Screen sharing through xdg-desktop-portal-wlr works without a manual
  `dbus-update-activation-environment` in rc.lua. somewm now exports
  `WAYLAND_DISPLAY`, `DISPLAY` and `XDG_CURRENT_DESKTOP` to the systemd user
  manager and the D-Bus activation environment at startup, and sets
  `XDG_CURRENT_DESKTOP=somewm` when nothing set it, so `somewm.portal` matches.
- Screen shares no longer freeze on the first frame. somewm now offers
  ext-image-copy-capture-v1 with output capture sources, which
  xdg-desktop-portal-wlr uses in place of wlr-screencopy.

## [1.4.6] - 2026-09-24

Patch release. 35 commits since 1.4.5: drawing tablets, touchscreens, hot-reload
state, and fake screens. Only additions to the API; existing rc.lua configs run
unchanged.

### Added

- Drawing tablets (tablet-v2). Pressure, tilt, distance, rotation, slider,
  wheel, and pad buttons, rings and strips reach apps that support tablets;
  other apps, wibars and titlebars get pointer motion and a left click on tip.
  `awful.input.rules` take `tool_mode`, `map_to_output`, `map_to_region` and
  `map_from_region`
- `map_to_output` takes a connector name, a `"make model serial"` identifier
  that survives the connector being renumbered, or a list tried in order
- Touchscreens (`wl_touch`). A tap clicks apps that do not handle touch,
  wibars and titlebars included; `emulate_pointer = false` in a touch rule
  turns that off. A touch device maps onto the only enabled output by default
- Lid and tablet-mode switches emit `switch::toggle` with `device_name`, `type`
  and `state`
- `awesome.dpms_ignore_activity = true` stops input from turning monitors back
  on after DPMS off
- A `somewm-portals.conf` is installed. Portals default to gtk, Screenshot and
  ScreenCast stay on wlr, and Inhibit is disabled so apps use the Wayland
  idle-inhibit protocol instead
- A panic prints Lua and C tracebacks
- An unsupported input device is logged

### Fixed

- Key bindings run their `on_release` callbacks
- A hot-reload restores each tag's clients, selection, layout,
  `master_width_factor`, `master_count`, `column_count` and `gap`, and each
  client's explicitly set floating state. See DEVIATIONS.md for the matching
  rules
- `awesome.startup` is true during a hot-reload, as it is on an AwesomeWM
  restart
- Moving the pointer over an open popup after a hot-reload no longer reads
  freed memory
- Assigning `screen.primary` changes the primary screen and emits
  `primary_changed`
- Fake screens are arranged and show their own tags, each has its own workarea
  from its wibar struts, and a wibar moves to a remaining screen when its fake
  screen is removed
- Titlebar button events on the left, right and bottom titlebars carry
  titlebar-relative coordinates, so clicks land on the right button
- Key bindings accept literal Unicode keys such as `"ä"`, and prompts count
  UTF-8 characters correctly
- A fullscreen request naming an output (e.g. `wl-mirror --fullscreen-output`)
  goes to that output
- libinput settings such as `tap_to_click` and `accel_speed` apply to every
  input device, not only pointers
- `c.content` and `root.content` crop client-side decoration shadow margins
  instead of squeezing them in, and follow the buffer transform
- `awful.widget.keyboardlayout` no longer shows a truncated option as an extra
  layout ("gr" instead of "us"). Port of AwesomeWM PR #4118
- `somewm --check` resolves `require` through Lua's package path, so somewm's
  own modules and installed rocks like `lfs` are no longer reported missing.
  `somewm --check rc.lua` with no directory reads the whole config, and the
  boot scan reads the same files as `--check`
- `somewm --check` no longer flags client icon use, which the shipped config
  tripped
- The systemd session wrapper no longer deletes other Wayland sessions' sockets
  from `XDG_RUNTIME_DIR`
- Builds on libcs without `execinfo` or `dlvsym`, such as musl
- The graph widget unit tests run with luassert 1.7

## [1.4.5] - 2026-09-01

Patch release. 10 commits since 1.4.4: shadows, config checking, and two build
fixes. No API changes; existing rc.lua configs run unchanged.

### Added

- Shadows take `spread`, `corner_radius`, and an alpha channel on their colour
- `somewm --check` detects a GTK application built inside the compositor,
  `Gtk.IconTheme.get_default()`, bare `xrdb`, client icon use, and
  `xsettingsd`. Every finding it can explain now prints a link to the section
  of the migration guide that explains it

### Fixed

- `somewm --check` and the startup scan read the whole config. A `require()`
  whose name had no dot was treated as a standard library and skipped, so a
  config split across modules was never read past its `rc.lua`
- A pattern found during startup no longer refuses the config. It reports and
  loads; a config that genuinely hangs is still caught by the load alarm
- Only the first occurrence of each pattern in a file was examined, so a
  mention in a comment hid the real use below it
- A line matching several patterns for one tool was reported once per pattern
- `require("pkg.mod." .. name)` left a trailing dot, which resolved to a `//`
  path and scanned the same file twice
- The `xset` patterns matched `xsettingsd`, which is a different program
- A missing module is reported at the line of its `require`, not line 0
- `awesome.get_xproperty` and `awesome.set_xproperty` are not defined, so
  calling either one aborts the config. `--check` ranks them critical and points
  at `awesome.startup`
- A shadow with a diagonal offset no longer shows a darker square at the corner
  where both fill strips overlapped, and no longer cuts off hard at the corners
- Fractional placement margins no longer grow an attached drawable by a pixel
  per pass until the C stack overflows. Port of AwesomeWM PR #4122
- PAM is found on distributions that ship no `pam.pc`, by looking for the header
  and library directly
- Builds on 32-bit architectures, where comparing `lua_Integer` against
  `UINT32_MAX` raised `-Wsign-compare`
- `somewm-client test start` keeps its state directory when a start fails, so
  the log it names is still there to read

### Changed

- Shadows are drawn as the frame grown by `spread`, moved by its offset, and
  faded over the radius on every side with rounded corners. `clip_directional`
  no longer has an effect
- `SOMEWM_TEST_KEEP_FAILED` is removed. A failed start always keeps its state
  directory, and the next start under that name clears it

## [1.4.4] - 2026-08-20

Patch release. 10 commits since 1.4.3: client popups, input routing, and idle
inhibitors. No API changes; existing rc.lua configs run unchanged.

### Fixed

- Client popup menus open where the application asked, instead of offset up and
  left by the border width and titlebar height, and no longer get cropped at the
  client's content edge. Context menus routinely open above and left of the
  pointer, so this was visible in Firefox and anything else with a context menu
- Popups paint above client borders and shadows instead of behind them
- X11 clients keep the pointer grab when you click the window that already has
  focus, so games no longer lose mouse capture on every click
- Scroll ticks reach the mousegrabber as buttons 4/5, as they do in AwesomeWM.
  BTN_SIDE and BTN_EXTRA no longer land in those slots; they are buttons 8/9
- Clicking a wibar no longer fires the root button binding on top of whatever
  the wibar did with the click
- Pointer focus unpins on the seat's button count instead of a local latch, so a
  release swallowed by a mousegrabber no longer pins focus to a stale surface
- Destroying an idle inhibitor recomputes after wlroots unlinks it, so idle
  timers are no longer latched off for the rest of the session
- Systray icons size by the theme's `base_size` rather than the source pixmap,
  so an app publishing a 256x256 icon no longer takes a 256px wide slot with the
  icon letterboxed inside it
- Tag names that are empty or unset no longer read through a null pointer

## [1.4.3] - 2026-08-08

Patch release. 25 commits since 1.4.2: a hot-reload rework, wlroots 0.20
support, and border geometry fixes. One property removed to match upstream
AwesomeWM; existing rc.lua configs otherwise run unchanged.

### Added

- wlroots 0.20 support, alongside 0.19. The build picks whichever version the
  system provides; `-Dwlroots_version` forces the choice. Restores the build
  on Debian 13 and Ubuntu 24.04 (#579)
- Restart test suite: assertions on both sides of a real `awesome.restart()`,
  driven from outside through `somewm-client test`
- `make check-qa` runs luacheck, mirroring upstream AwesomeWM

### Fixed

- Hot-reload closes the old Lua state instead of leaking it, ending the
  ~90 MB RSS growth per `awesome.restart()` (#574)
- Hot-reload no longer crashes in lgi after reload: lgi's C libraries are
  pinned across the state close (#465)
- naughty and the status notifier watcher release their D-Bus names and
  registrations on exit, so notifications and the systray survive reloads
- Both rebuild paths reset C-held Lua state, including the config-timeout
  recovery path
- Border width no longer inflates client size: geometry is border-exclusive
  as in AwesomeWM, fixing titlebar positioning, shadow sizing, clipping, and
  `c.content` capture offsets
- Destroying the focused client emits `unfocus` and `property::active`,
  matching AwesomeWM
- Timers armed during the refresh cycle wake the poll, so an idle session no
  longer sleeps past a due `gears.timer`
- The seat advertises pointer and keyboard capabilities at startup, not only
  after the first input device appears
- `print()` from rc.lua reaches redirected logs (stdout is line-buffered)
- awful.ipc parses under Lua 5.5 (loop variables are read-only there)
- tasklist and drawable no longer swallow widget errors; undefined-variable
  bugs fixed in ipc, systray tooltips, and focus_tracker
- `clickfinger_button_map` initialized (touchpad clickfinger crash)

### Removed

- `client_shape_input` property and `awful.client.shape.update.input`,
  matching upstream AwesomeWM's revert of the feature (#4100). The drawin
  `shape_input` property is unaffected.

### Notes

- AwesomeWM baseline unchanged from 1.4.0, plus ported upstream fixes #4100
  and #3998.
- See [`DEVIATIONS.md`](DEVIATIONS.md) for Wayland vs X11 differences.

## [1.4.2] - 2026-06-22

Patch release. 43 commits since 1.4.1: mostly bug fixes, plus a few additive
features. No public API breaks; existing rc.lua configs run unchanged.

### Added

- `somewm::ready` and `xwayland::ready` signals, also exposed as `awesome.*`
  properties and re-emitted on hot-reload
- `-c NONE` to start without loading any user config
- XKB keyboard model and rules selection
- `screenshot` interactive (snipping) subcommand in the somewm-client CLI

### Fixed

- Compositor terminates cleanly on SIGTERM/SIGINT and Ctrl-Alt-Backspace
- Timer-driven widget redraws now present on an otherwise idle session (clocks update)
- Client buffer flush deferred out of the map signal emit (disconnect-mid-map crash)
- Titlebar hover no longer leaks pointer events to the client beneath it
- Aerosnap placeholder deferred by dwell, removing cross-monitor flicker
- `request::tag` nil-guard restored for `transient_for.screen`
- `createmon()` bails cleanly when an output commit fails (partial hotplug)
- Per-client geometry signals emitted on the xdg fullscreen path
- Hot-reload assigns all client screens before emitting restore signals
- Drawin struts aggregated per explicit screen pointer (multi-monitor)
- `c.content` captured via scene-tree walk and scaled to logical size on HiDPI
- Screenshot snipping overlay rendered at logical resolution

### Changed

- Default build is optimized release with no sanitizers (packaging-relevant)
- Build supports Lua 5.5; added a `lua_pkg` override
- Cleaned `-Werror` failures under GCC 15/16; stopped propagating `-Werror`
  into the wlroots, v4l-utils, and libdisplay-info subprojects

### Notes

- AwesomeWM baseline unchanged from 1.4.0.
- See [`DEVIATIONS.md`](DEVIATIONS.md) for Wayland vs X11 differences.

## [1.4.1] - 2026-04-24

Patch release. 19 commits since 1.4.0, all bug fixes and one additive
signal change. No public API breaks; existing rc.lua configs run unchanged.

### Fixed

- Use-after-free of `wlr_scene_tree` via `wlr_surface->data`
- SEGV on monitor unplug from missing surface cleanup (#442)
- `createmon()` hardening for partial monitor init failures (#477)
- Carousel: clients render across monitors when outside the carousel layout
- Borders stay visible when a client is partially offscreen
- Pointer enter delivered to newly mapped layer-shell surfaces
- Pointer focus re-evaluated after the banning refresh
- `LyrOverlay` placement preserved for override-redirect clients (XWayland stacking)
- wibox: opacity and border properties propagate to the underlying C drawin
- wibox: A1 surface format restored for shape masks
- Idle-inhibit exclude mechanism honored again (#446)
- Icon resolution falls back to `.desktop` entries when class isn't a theme icon
- Keygrabber stops key repeat when starting mid-press
- Keyboard layout `next_layout()` off-by-one in wrap-around
- README links point at the 1.4 docs site

### Changed

- The `exit` signal now carries a `restart` boolean argument: `true` on
  hot-reload, `false` on shutdown. Matches AwesomeWM behavior. Existing
  handlers that ignore arguments are unaffected.

### Notes

- AwesomeWM baseline unchanged from 1.4.0.
- See [`DEVIATIONS.md`](DEVIATIONS.md) for Wayland vs X11 differences.

## [1.4.0] - 2026-04-07

First stable release. SomeWM 1.4 = AwesomeWM 4.4 on Wayland.

### Added

- In-process Lua hot-reload for `awesome.restart()` - tears down and rebuilds the Lua VM while Wayland clients survive (#366)
- Carousel layout - niri-style scrollable tiling with per-column focus (#351)
- Animated tiling transitions with configurable easing and duration (#362)
- Lock screen with PAM authentication (#201)
- IPC client (`somewm-client`) with ~45 commands, event subscription, and shell completions (#338)
- First-class `output` object for Wayland monitor management (#290)
- Tag persistence across monitor hotplug (#312)
- Overflow layout with scrollbar support (#370)
- Per-device input rules via `awful.input.rules`
- Lua-settable idle inhibition via `awesome.idle_inhibit`
- Gesture module (`awful.gesture`) with wlr_pointer_gestures_v1 support
- Layer surface Lua API for layer-shell surfaces
- Screen fractional scaling via `screen.scale`
- Level-aware logging with `--verbose` flag (#191)
- Improved `--check` mode with suppression, severity filter, and GTK detection
- Systemd service units and session wrapper for distro packagers
- XDG desktop portal file for xdg-desktop-portal-wlr screen sharing
- Wallpaper caching for instant tag switching
- Libinput touchpad/trackpoint configuration
- Client aspect ratio constraints for resize
- `awesome.startup` property (#253)
- Runtime cursor theme and size configuration

### Fixed

- XWayland dialogs now float correctly via `_NET_WM_WINDOW_TYPE` (#337, #364)
- `screen:disconnect_signal()` implemented (#363)
- `root._remove_key()` implemented for dynamic keybinding removal (#405)
- EWMH `_NET_CLIENT_LIST_STACKING` updates enabled in stack operations (#406)
- Keygrabber release events now fire with `"release"` event type (#409)
- Crash when closing foot near XWayland clients (#386)
- Browser tab drag to wibar area (#318)
- Shadow geometry resize performance - excessive damage eliminated (#373)
- 6 naughty notification fixes: icon resolution (#343), ActionInvoked on dismiss (#344), timeout with `ruled.notification` (#345), GC ghost notifications (#346), `beautiful.notification_*` properties (#347), stuck notifications (#193)
- Hot-reload stability: Lgi FFI closure guard, GDBus singleton bypass, systray snapshot/restore, tiled client order preservation, stale titlebar/drawin cleanup
- Multi-monitor hotplug lifecycle (6 bugs including screen add ordering, layoutlist crash, scale reentrancy)
- Fullscreen clients now render above wibars (#368, #317)
- Client resize performance regression from shape updates (#359)
- Minimized clients no longer reappear after switching tags (#217)
- Lock screen covers all screens and survives hotplug (#353, #357)
- XWayland position sync for popup menu placement (#320)
- Firefox saved-geometry regression on map (#321)
- XWayland keyboard focus delivery in Lua focus path
- Various SEGV and use-after-free fixes in screen, spawn, drawin, and client lifecycle
- XKB multi-layout keyboard switching and widget display
- Pointer focus over titlebars, borders, and on client map
- Drag motion events delivered to drag source client
- Snap preview crash from format mismatch

### Changed

- 26-file AwesomeWM symbol alignment refactor for code-level parity
- 17 upstream AwesomeWM PRs ported (see `UPSTREAM_PORTS.md`)
- Dead xproperty stub functions and unused button matching code removed
- `selection()` crash converted to deprecation warning (use `selection.getter{}`)
- Build: strict GCC warnings enabled, LuaJIT preferred in auto-detection

### Notes

- AwesomeWM baseline: [`fa805ab4`](https://github.com/awesomeWM/awesome/commit/fa805ab465821c54094126b71a92acf2eba17674) (latest port: 2026-04-01)
- See [`DEVIATIONS.md`](DEVIATIONS.md) for all known Wayland vs X11 differences
- See [`UPSTREAM_PORTS.md`](UPSTREAM_PORTS.md) for ported AwesomeWM PRs

## [0.5.0] - 2026-01-02

### Breaking Changes

- **Build system migrated to meson** (https://github.com/trip-zip/somewm/discussions/117):
  - Now requires `meson` and `ninja` to build
  - wlroots 0.19 is bundled and built automatically (system wlroots 0.19 used if available)
  - `config.mk` removed - use `meson configure build` to change options
  - Old make targets removed: `install-local`, `install-session`, `uninstall-local`, `uninstall-session`
  - Build commands unchanged: `make` and `sudo make install` still work

- **CLI flags changed for AwesomeWM compatibility** (#4):
  - `-c` now specifies config file (was `-C`)
  - `-k` now runs config check (was `-c`)
  - If you were using `-C /path/to/config`, change to `-c /path/to/config`
  - If you were using `-c /path/to/config` for checking, change to `-k /path/to/config`

### Added

- ASAN/UBSAN build support via `make asan` for debugging memory issues
- Runtime cursor theme and size changing via `root.cursor_theme()` and `root.cursor_size()` (#177)
- Startup now respects `XCURSOR_THEME` and `XCURSOR_SIZE` environment variables (#177)

## [0.4.0] - 2025-12-28

### Added
- Dynamic keybinding removal (#15)
- Scroll wheel support in mousebinds (#16)
- Complete button press/release signals on clients (#17)
- Cursor shape changing via `root.cursor()` (#18)

### Notes
- XKB layout switching moved to 0.5.0 (Wayland limitation with documented workaround)

## [0.3.0] - 2025-12-21

Initial public release with core AwesomeWM compatibility.

[Unreleased]: https://github.com/trip-zip/somewm/compare/v1.4.6...HEAD
[1.4.6]: https://github.com/trip-zip/somewm/compare/v1.4.5...v1.4.6
[1.4.5]: https://github.com/trip-zip/somewm/compare/v1.4.4...v1.4.5
[1.4.4]: https://github.com/trip-zip/somewm/compare/v1.4.3...v1.4.4
[1.4.3]: https://github.com/trip-zip/somewm/compare/v1.4.2...v1.4.3
[1.4.2]: https://github.com/trip-zip/somewm/compare/v1.4.1...v1.4.2
[1.4.1]: https://github.com/trip-zip/somewm/compare/v1.4.0...v1.4.1
[1.4.0]: https://github.com/trip-zip/somewm/compare/0.5.0...v1.4.0
[0.5.0]: https://github.com/trip-zip/somewm/compare/0.4.0...0.5.0
[0.4.0]: https://github.com/trip-zip/somewm/compare/0.3.0...0.4.0
[0.3.0]: https://github.com/trip-zip/somewm/releases/tag/0.3.0
