---------------------------------------------------------------------------
--- Default lockscreen module for somewm.
--
-- Provides a simple but complete lockscreen with visual feedback.
-- Creates one wibox per screen: an interactive wibox with password UI on the
-- primary screen, and opaque cover wiboxes on all other screens.
--
-- Usage:
--    require("lockscreen").init()
--    -- Then bind awesome.lock to a key, e.g.:
--    awful.key({ modkey, "Shift" }, "Escape", awesome.lock)
--
-- @module lockscreen
---------------------------------------------------------------------------

local wibox = require("wibox")
local awful = require("awful")
local gears = require("gears")
local beautiful = require("beautiful")

local lockscreen = {}

-- State
local initialized = false
local surfaces = {}  -- keyed by screen
local interactive_screen = nil
local password = ""
local grabber = nil
local failed_attempts = 0
local failure_recent = false  -- for 2 seconds after a failure PAM set no delay on
local caps_lock = false
local verifying = false  -- from Return until the attempt has a result
local countdown = nil  -- refreshes the status each second while PAM delays
local failure_flash = nil  -- ends failure_recent

-- Widget references (for interactive surface)
local password_dots = nil
local status_text = nil
local clock = nil

-- Configuration (populated in init after beautiful is loaded)
local config = {}

-- Default values
local defaults = {
    bg_color     = "#1a1a2e",
    fg_color     = "#e0e0e0",
    input_bg     = "#2a2a4e",
    border_color = "#4a4a6e",
    error_color  = "#ff6b6b",
    font         = "sans 14",
    font_large   = "sans bold 48",
    clock_format = "%H:%M",
    date_format  = "%A, %B %d",
    lock_screen  = nil, -- screen object or function()->screen; default: screen.primary
    wallpaper    = nil,
    wallpaper_overlay = "#000000aa",
}

-- Count UTF-8 codepoints in a string (LuaJIT lacks the utf8 library)
local function utf8_len(s)
    local count = 0
    for i = 1, #s do
        local b = s:byte(i)
        if b < 0x80 or b >= 0xC0 then
            count = count + 1
        end
    end
    return count
end

-- Check if Caps Lock modifier is active
local function has_caps_lock(modifiers)
    for _, mod in ipairs(modifiers) do
        if mod == "Lock" then return true end
    end
    return false
end

-- Helper to set status text with color
local function set_status(text, is_error)
    if not status_text then return end
    local color = is_error and config.error_color or config.fg_color
    status_text.markup = string.format('<span foreground="%s">%s</span>', color, text)
end

-- The only writer of the status text besides "Verifying...". Starts the
-- countdown while PAM delays the next attempt and stops it at 0.
local function refresh_status()
    local delay, message = awesome._auth_status()
    if delay > 0 then
        if not countdown.started then countdown:start() end
    elseif countdown.started then
        countdown:stop()
    end
    -- The delay text adds its own period after the reason.
    local reason = message
        and gears.string.xml_escape((message:gsub("%s+$", ""):gsub("%.$", "")))
        or "Wrong password"
    if delay > 0 then
        set_status(string.format("%s. Try again in %ds", reason, math.ceil(delay)), true)
    elseif failure_recent then
        set_status(reason, true)
    elseif caps_lock then
        set_status("Caps Lock is on", true)
    elseif failed_attempts == 1 then
        set_status("Enter password to unlock (1 failed attempt)", false)
    elseif failed_attempts > 1 then
        set_status(string.format("Enter password to unlock (%d failed attempts)",
            failed_attempts), false)
    else
        set_status("Enter password to unlock", false)
    end
end

local function stop_status_timers()
    failure_recent = false
    if countdown.started then countdown:stop() end
    if failure_flash.started then failure_flash:stop() end
end

-- Build the interactive layout (clock + date + password + status)
local function build_interactive_layout()
    clock = wibox.widget({
        format = config.clock_format,
        font = config.font_large,
        halign = "center",
        widget = wibox.widget.textclock,
    })

    local date_widget = wibox.widget({
        format = config.date_format,
        font = config.font,
        halign = "center",
        widget = wibox.widget.textclock,
    })

    password_dots = wibox.widget({
        text = "",
        font = config.font,
        halign = "center",
        valign = "center",
        widget = wibox.widget.textbox,
    })

    status_text = wibox.widget({
        text = "Enter password to unlock",
        font = config.font,
        halign = "center",
        widget = wibox.widget.textbox,
    })

    local input_box = wibox.widget({
        {
            {
                password_dots,
                left = 20,
                right = 20,
                top = 12,
                bottom = 12,
                widget = wibox.container.margin,
            },
            bg = config.input_bg,
            widget = wibox.container.background,
        },
        margins = 2,
        color = config.border_color,
        widget = wibox.container.margin,
    })

    local input_container = wibox.widget({
        input_box,
        forced_width = 280,
        forced_height = 48,
        widget = wibox.container.constraint,
    })

    return wibox.widget({
        {
            {
                {
                    clock,
                    fg = config.fg_color,
                    widget = wibox.container.background,
                },
                {
                    date_widget,
                    fg = config.fg_color,
                    widget = wibox.container.background,
                },
                {
                    forced_height = 40,
                    widget = wibox.container.background,
                },
                {
                    input_container,
                    halign = "center",
                    widget = wibox.container.place,
                },
                {
                    {
                        status_text,
                        fg = config.fg_color,
                        widget = wibox.container.background,
                    },
                    top = 16,
                    widget = wibox.container.margin,
                },
                spacing = 8,
                layout = wibox.layout.fixed.vertical,
            },
            halign = "center",
            valign = "center",
            widget = wibox.container.place,
        },
        bg = config.bg_color,
        widget = wibox.container.background,
    })
end

-- Build the same full-box background layers for covers and the password surface.
local function build_root(interactive)
    local ui = interactive and build_interactive_layout() or nil
    if not config.wallpaper then
        return ui or wibox.widget({
            bg = config.bg_color,
            widget = wibox.container.background,
        })
    end
    local layers = wibox.layout.stack()
    layers:add(wibox.widget({
        image = config.wallpaper,
        upscale = true,
        downscale = true,
        halign = "center",
        valign = "center",
        widget = wibox.widget.imagebox,
    }))
    layers:add(wibox.widget({
        bg = config.wallpaper_overlay,
        widget = wibox.container.background,
    }))
    if ui then layers:add(ui.widget) end
    return layers
end

-- Determine which screen should get the interactive lock UI
local function get_interactive_screen()
    if config.lock_screen then
        if type(config.lock_screen) == "function" then
            return config.lock_screen()
        end
        return config.lock_screen
    end
    return screen.primary
end

-- Create a cover wibox for a non-interactive screen
local function create_cover(s)
    local wb = wibox({
        visible = false,
        ontop = true,
        bg = config.bg_color,
        x = s.geometry.x,
        y = s.geometry.y,
        width = s.geometry.width,
        height = s.geometry.height,
    })
    wb.widget = build_root(false)
    awesome.add_lock_cover(wb)
    return wb
end

-- Create the interactive wibox for the password screen
local function create_interactive(s)
    local layout = build_root(true)
    local wb = wibox({
        visible = false,
        ontop = true,
        bg = config.bg_color,
        x = s.geometry.x,
        y = s.geometry.y,
        width = s.geometry.width,
        height = s.geometry.height,
        widget = layout,
    })
    awesome.set_lock_surface(wb)
    return wb
end

local function set_visibility_all_surfaces(visible)
    for _, wb in pairs(surfaces) do
        wb.visible = visible
    end
end

-- Rebuild all lock surfaces for current screen layout
local function rebuild_surfaces()
    -- Clean up existing surfaces
    set_visibility_all_surfaces(false)
    awesome.clear_lock_covers()
    surfaces = {}

    interactive_screen = get_interactive_screen()

    for s in screen do
        if s == interactive_screen then
            surfaces[s] = create_interactive(s)
        else
            surfaces[s] = create_cover(s)
        end
    end
end

--- Initialize the lockscreen module
-- @tparam[opt] table opts Configuration options
function lockscreen.init(opts)
    if initialized then return end
    initialized = true

    opts = opts or {}

    -- Resolve config: opts > beautiful.lockscreen_* > beautiful core > defaults
    local theme_fallbacks = {
        bg_color     = "bg_normal",
        fg_color     = "fg_normal",
        input_bg     = "bg_focus",
        border_color = "border_color_active",
        error_color  = "bg_urgent",
    }
    for k, default in pairs(defaults) do
        local value = opts[k]
        if value == nil then value = beautiful["lockscreen_" .. k] end
        if value == nil and theme_fallbacks[k] then
            value = beautiful[theme_fallbacks[k]]
        end
        if value == nil then value = default end
        config[k] = value
    end
    -- Special case: font fallback to beautiful.font
    if opts.font == nil and beautiful.lockscreen_font == nil then
        config.font = beautiful.font or defaults.font
    end
    -- lock_screen is not a beautiful property
    if opts.lock_screen ~= nil then
        config.lock_screen = opts.lock_screen
    end
    config.wallpaper = opts.wallpaper
    if config.wallpaper == nil then
        config.wallpaper = beautiful.lockscreen_wallpaper
    end
    if config.wallpaper then
        config.wallpaper = gears.surface.load(config.wallpaper)
    end

    countdown = gears.timer({ timeout = 1, callback = refresh_status })
    failure_flash = gears.timer({
        timeout = 2,
        single_shot = true,
        callback = function()
            failure_recent = false
            refresh_status()
        end,
    })

    -- Build surfaces for all screens
    rebuild_surfaces()

    -- Handle screen hotplug
    screen.connect_signal("added", function(s)
        if not surfaces[s] then
            -- With no password UI anywhere (the last screen went away), this
            -- screen gets it; a cover alone would leave no way to unlock.
            if interactive_screen and surfaces[interactive_screen] then
                surfaces[s] = create_cover(s)
            else
                interactive_screen = s
                surfaces[s] = create_interactive(s)
            end
            -- If we're currently locked, show the new surface immediately
            if awesome.locked then
                surfaces[s].visible = true
            end
        end
    end)

    screen.connect_signal("removed", function(s)
        local wb = surfaces[s]
        if wb then
            wb.visible = false
            if s == interactive_screen then
                -- Interactive screen removed during lock - migrate
                awesome.clear_lock_surface()
                surfaces[s] = nil
                -- Pick a new interactive screen. During "removed" the screen
                -- is still in the list and can still be screen.primary, so
                -- skip it. With none left, the next "added" takes the UI.
                interactive_screen = nil
                if screen.primary and screen.primary ~= s then
                    interactive_screen = screen.primary
                else
                    for other in screen do
                        if other ~= s then
                            interactive_screen = other
                            break
                        end
                    end
                end
                if interactive_screen and not surfaces[interactive_screen] then
                    surfaces[interactive_screen] = create_interactive(interactive_screen)
                    if awesome.locked then
                        surfaces[interactive_screen].visible = true
                    end
                elseif interactive_screen and surfaces[interactive_screen] then
                    -- Convert existing cover to interactive
                    awesome.remove_lock_cover(surfaces[interactive_screen])
                    surfaces[interactive_screen] = create_interactive(interactive_screen)
                    if awesome.locked then
                        surfaces[interactive_screen].visible = true
                    end
                end
            else
                awesome.remove_lock_cover(wb)
                surfaces[s] = nil
            end
        end
    end)

    -- A surface is always its screen's box: outputs come up at scale 1 and
    -- get their configured scale afterwards, and adding an output repacks
    -- the layout, both of which move or resize a screen that already has a
    -- surface. The widget tree follows the new box; nothing is rebuilt.
    screen.connect_signal("property::geometry", function(s)
        local wb = surfaces[s]
        if wb then
            wb:geometry(s.geometry)
        end
    end)

    -- Handle lock activation
    awesome.connect_signal("lock::activate", function()
        password = ""
        if password_dots then password_dots.text = "" end
        failed_attempts = 0
        caps_lock = false
        verifying = false
        stop_status_timers()
        refresh_status()

        -- Show all lock surfaces
        set_visibility_all_surfaces(true)

        grabber = awful.keygrabber({
            autostart = true,
            stop_key = nil,
            -- The code path "append input key to password" below can deal with
            -- modkey input as well, i.e., it is filtered out. However, by masking
            -- them right away, it is computationally more efficient.
            mask_modkeys = true,
            keypressed_callback = function(_, mod, key, _)
                caps_lock = mod ~= nil and has_caps_lock(mod)
                if key == "Return" then
                    if verifying or awesome._auth_status() > 0 then return end
                    verifying = true
                    set_status("Verifying...", false)
                    gears.timer.start_new(0.05, function()
                        verifying = false
                        if awesome.authenticate(password) then
                            awesome.unlock()
                        else
                            failed_attempts = failed_attempts + 1
                            password = ""
                            if password_dots then password_dots.text = "" end
                            if awesome._auth_status() > 0 then
                                failure_recent = false
                                failure_flash:stop()
                            else
                                failure_recent = true
                                failure_flash:again()
                            end
                            refresh_status()
                        end
                        return false
                    end)
                    return
                elseif key == "BackSpace" then
                    if #password > 0 then
                        -- Keygrabber delivers one character per event, so
                        -- removing the last byte-sequence added is sufficient.
                        -- Walk backwards past any UTF-8 continuation bytes.
                        local i = #password
                        while i > 1 and password:byte(i) >= 0x80
                              and password:byte(i) < 0xC0 do
                            i = i - 1
                        end
                        password = password:sub(1, i - 1)
                    end
                    if password_dots then
                        password_dots.text = string.rep("\xE2\x97\x8F", utf8_len(password))
                    end
                elseif key == "Escape" then
                    password = ""
                    if password_dots then password_dots.text = "" end
                -- Append input key to password
                elseif #key >= 1 and key:byte(1) >= 0x20 then
                    if #password > 256 then return end
                    -- Only append single-character keys (which may still have
                    -- a multi-byte UTF-8 encoding), but do not add control
                    -- keys like "Shift_R" to password.
                    if utf8_len(key) > 1 then return end
                    password = password .. key
                    if password_dots then
                        password_dots.text = string.rep("\xE2\x97\x8F", utf8_len(password))
                    end
                end
                refresh_status()
            end,
        })
    end)

    -- Handle unlock
    awesome.connect_signal("lock::deactivate", function()
        set_visibility_all_surfaces(false)
        password = ""
        if password_dots then password_dots.text = "" end
        stop_status_timers()
        if grabber then
            grabber:stop()
            grabber = nil
        end
    end)
end

return lockscreen
