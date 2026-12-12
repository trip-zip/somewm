local beautiful = require("beautiful")
local gobject = require("gears.object")
local animation_policy = require("somewm.animation_policy")
local enabled = true
local desktop_reduced_motion = false
local reduced_motion_override = nil

local function mark_dirty()
    if awesome and awesome._clay_dirty then awesome._clay_dirty() end
end

local function effective_reduced_motion()
    if reduced_motion_override ~= nil then return reduced_motion_override end
    return desktop_reduced_motion
end

local animation = gobject {
    enable_properties = true,
    enable_auto_signals = false,
}
animation.layout_duration = 0

function animation:get_enabled()
    return enabled
end

function animation:set_enabled(value)
    assert(type(value) == "boolean", "animation.enabled must be a boolean")
    if enabled == value then return end
    enabled = value
    mark_dirty()
    self:emit_signal("property::enabled", enabled)
end

function animation:get_reduced_motion()
    return effective_reduced_motion()
end

-- Runs assign and reports the effective value when it changed.
local function change_reduced_motion(assign)
    local before = effective_reduced_motion()
    assign()
    local after = effective_reduced_motion()
    if after ~= before then
        mark_dirty()
        animation:emit_signal("property::reduced_motion", after)
    end
end

function animation:set_reduced_motion(value)
    assert(value == nil or type(value) == "boolean",
        "animation.reduced_motion must be a boolean or nil")
    change_reduced_motion(function() reduced_motion_override = value end)
end

-- Follow desktop reduced-motion settings over the XDG portal and gsettings
-- when running inside a session with D-Bus/LGI. Failures stay silent so unit
-- tests and minimal sessions without portals keep working.
local function watch_desktop_reduced_motion()
    local ok, lgi = pcall(require, "lgi")
    if not ok or not lgi or not lgi.Gio or not lgi.GLib then return end
    local Gio, GLib = lgi.Gio, lgi.GLib
    local appearance, interface = "org.freedesktop.appearance", "org.gnome.desktop.interface"
    local portal_reduced, gnome_disabled = nil, nil
    -- The portal's answer wins over the gsettings key.
    local function apply(ns, key, value)
        if ns == appearance and key == "reduced-motion" and type(value) == "number" then
            portal_reduced = value == 1
        elseif ns == interface and key == "enable-animations" and type(value) == "boolean" then
            gnome_disabled = not value
        end
        local reduced = portal_reduced
        if reduced == nil then reduced = gnome_disabled end
        if reduced ~= nil then
            change_reduced_motion(function() desktop_reduced_motion = reduced end)
        end
    end
    local function unwrap(variant)
        if not variant then return nil end
        local val = variant.value
        while type(val) == "userdata" and val.value ~= nil do val = val.value end
        return val
    end
    local function on_exit(fn)
        if awesome.connect_signal then
            awesome.connect_signal("exit", function() pcall(fn) end)
        end
    end
    pcall(function()
        local bus = Gio.bus_get_sync(Gio.BusType.SESSION, nil)
        if not bus then return end
        local cancellable = Gio.Cancellable.new()
        on_exit(function() cancellable:cancel() end)
        local function read_portal(ns, key)
            bus:call(
                "org.freedesktop.portal.Desktop",
                "/org/freedesktop/portal/desktop",
                "org.freedesktop.portal.Settings",
                "ReadOne",
                GLib.Variant("(ss)", {ns, key}),
                GLib.VariantType("(v)"),
                Gio.DBusCallFlags.NO_AUTO_START,
                1000,
                cancellable,
                function(conn, res)
                    local call_ok, ret = pcall(conn.call_finish, conn, res)
                    if call_ok and ret and #ret >= 1 then apply(ns, key, unwrap(ret[1])) end
                end
            )
        end
        read_portal(appearance, "reduced-motion")
        read_portal(interface, "enable-animations")
        local subscription = bus:signal_subscribe(
            "org.freedesktop.portal.Desktop",
            "org.freedesktop.portal.Settings",
            "SettingChanged",
            "/org/freedesktop/portal/desktop",
            nil,
            Gio.DBusSignalFlags.NONE,
            function(_, _, _, _, _, params)
                if not params or #params < 3 then return end
                apply(params[1], params[2], unwrap(params[3]))
            end
        )
        on_exit(function() bus:signal_unsubscribe(subscription) end)
    end)
    pcall(function()
        local source = Gio.SettingsSchemaSource.get_default()
        if not source then return end
        local schema = source:lookup(interface, true)
        if not schema or not schema:has_key("enable-animations") then return end
        local settings = Gio.Settings.new(interface)
        if gnome_disabled == nil then
            apply(interface, "enable-animations", settings:get_boolean("enable-animations"))
        end
        local handler = settings.on_changed["enable-animations"]:connect(function(changed)
            apply(interface, "enable-animations", changed:get_boolean("enable-animations"))
        end)
        on_exit(function() lgi.GObject.signal_handler_disconnect(settings, handler) end)
    end)
end

if awesome and awesome._clay_dirty then
    watch_desktop_reduced_motion()
end

local seen = setmetatable({}, {__mode = "k"})
--- The duration for every trigger that has none of its own, in seconds.
-- Applies to layout too. With no duration configured, nothing animates; 0 snaps.
-- @beautiful beautiful.animation_duration
-- @tparam[opt=nil] number animation_duration

--- Tiled clients moving between slots, in seconds; 0 snaps.
-- Requiring the deprecated `somewm.layout_animation` sets 0.15.
-- @beautiful beautiful.animation_layout_duration
-- @tparam[opt=0] number animation_layout_duration

--- A client maximizing or going fullscreen, in seconds.
-- @beautiful beautiful.animation_maximize_duration
-- @tparam[opt=nil] number animation_maximize_duration

--- A client toggling floating, in seconds.
-- @beautiful beautiful.animation_floating_duration
-- @tparam[opt=nil] number animation_floating_duration

--- A client mapping, in seconds; needs an entrance from
-- `animation_appear` or `c.animation.appear`.
-- @beautiful beautiful.animation_appear_duration
-- @tparam[opt=nil] number animation_appear_duration

--- A client closing, in seconds; needs an exit from
-- `animation_disappear` or `c.animation.disappear`.
-- @beautiful beautiful.animation_disappear_duration
-- @tparam[opt=nil] number animation_disappear_duration

--- A tag switch, in seconds. Clients grow in and out unless
-- `c.animation.tag` or `animation_tag` names another entrance.
-- @beautiful beautiful.animation_tag_duration
-- @tparam[opt=nil] number animation_tag_duration

--- The border color easing on a focus change, in seconds.
-- @beautiful beautiful.animation_focus_duration
-- @tparam[opt=nil] number animation_focus_duration

--- The entrance every client maps with: `grow`, `scale`, `scale_top`,
-- `scale_bottom`, `scale_left`, `scale_right`, `slide_left`, `slide_right`,
-- `slide_up`, `slide_down`, `fade` or `none`. A table can combine words in the
-- array part with value keys in the hash part: `opacity` (0 to 1), `scale` (0
-- to 1, anchored at center unless paired with a scale word) and
-- `offset = {x, y}` in pixels. At most one slide or offset, one size effect
-- (`grow` or scale) and one fade apply, with words taking priority over keys.
-- @beautiful beautiful.animation_appear
-- @tparam[opt=nil] string|table animation_appear

--- The exit every client closes with, accepting the same words and value
-- tables (`opacity`, `scale`, `offset`) as `animation_appear`.
-- @beautiful beautiful.animation_disappear
-- @tparam[opt=nil] string|table animation_disappear

--- The entrance and exit on a tag switch, accepting the same words and value
-- tables (`opacity`, `scale`, `offset`) as `animation_appear`.
-- Defaults to `grow`; `c.animation.tag` can override it.
-- @beautiful beautiful.animation_tag
-- @tparam[opt="grow"] string|table animation_tag

--- Default easing curve for animations: `"ease_out"`, `"ease_in"`,
-- `"ease_in_out"`, `"linear"`, a cubic bezier table `{x1, y1, x2, y2}`, or a
-- function `f(progress) -> adjusted_progress`.
-- @beautiful beautiful.animation_easing
-- @tparam[opt="ease_out"] string|table|function animation_easing

--- Default delay in seconds before an animation begins.
-- @beautiful beautiful.animation_delay
-- @tparam[opt=0] number animation_delay

--- Per-trigger easing curve, overriding `animation_easing` for `<trigger>`
-- (`layout`, `maximize`, `floating`, `focus`, `appear`, `disappear` or `tag`).
-- @beautiful beautiful.animation_<trigger>_easing
-- @tparam[opt=nil] string|table|function animation_<trigger>_easing

--- Per-trigger delay in seconds, overriding `animation_delay` for `<trigger>`
-- (`layout`, `maximize`, `floating`, `focus`, `appear`, `disappear` or `tag`).
-- @beautiful beautiful.animation_<trigger>_delay
-- @tparam[opt=nil] number animation_<trigger>_delay

--- Extra delay in seconds per child of a layout.
-- @beautiful beautiful.animation_stagger
-- @tparam[opt=0] number animation_stagger

--- Default animation settings for panels (wiboxes, drawins, popups).
-- `animation_panel` sets both enter and exit when `animation_panel_enter` and
-- `animation_panel_exit` are unset. All three accept the same effect words and
-- value tables (`opacity`, `scale`, `offset`) as `animation_appear`.
-- @beautiful beautiful.animation_panel
-- @tparam[opt=nil] string|table animation_panel
-- @beautiful beautiful.animation_panel_duration
-- @tparam[opt=nil] number animation_panel_duration
-- @beautiful beautiful.animation_panel_enter
-- @tparam[opt=nil] string|table animation_panel_enter
-- @beautiful beautiful.animation_panel_exit
-- @tparam[opt=nil] string|table animation_panel_exit
-- @beautiful beautiful.animation_panel_properties
-- @tparam[opt=nil] string|table animation_panel_properties
-- @beautiful beautiful.animation_panel_easing
-- @tparam[opt=nil] string|table|function animation_panel_easing
-- @beautiful beautiful.animation_panel_delay
-- @tparam[opt=nil] number animation_panel_delay

--- Default animation settings for widgets that opt in via `.animation`.
-- @beautiful beautiful.animation_widget_duration
-- @tparam[opt=nil] number animation_widget_duration
-- @beautiful beautiful.animation_widget_easing
-- @tparam[opt=nil] string|table|function animation_widget_easing
-- @beautiful beautiful.animation_widget_delay
-- @tparam[opt=nil] number animation_widget_delay
-- @beautiful beautiful.animation_widget_stagger
-- @tparam[opt=nil] number animation_widget_stagger

local client_duration_keys = {}
for i, name in ipairs(animation_policy.client_triggers) do
    client_duration_keys[i] = "animation_" .. name .. "_duration"
end

-- A refused value animates nothing on any kind of object, as false does, so
-- the theme defaults do not apply either. A client flags the value and a
-- widget keeps it in animation_value. A wibox is skipped in drawin.c.
local function object_field(object)
    local private = object._private
    if private and (private.animation_foreign or private.animation_value ~= nil) then return false end
    return object.animation
end

local function resolve_field(object, policy)
    if policy and policy.field ~= nil then return policy.field end
    return object_field(object)
end

local theme_warned = {}

-- A theme value under key, read as the transition setting name. A value the
-- frame cannot read is ignored with one warning: the policy validator refuses
-- the same value on an object, and the theme has no assignment to refuse.
local function theme(key, name)
    local value = beautiful[key]
    if value == nil or animation_policy.transition_field(name, value, true) then return value end
    if not theme_warned[key] then
        theme_warned[key] = true
        require("gears.debug").print_warning("somewm.animation: beautiful." .. key
            .. " is not valid and is ignored")
    end
end

local function is_number(value) return type(value) == "number" end
local function is_set(value) return value ~= nil end

-- The one chain a setting resolves through: the object's table for the
-- trigger, the object's own setting, off, then the theme by trigger, by kind
-- and overall. off is what an ancestor's animation = false supplies.
local function resolve(field, trigger, kind, name, accept, off)
    local value
    if type(field) == "table" then
        local sub = trigger and field[trigger]
        -- An effect table is an entrance or exit, not a table of settings.
        if type(sub) == "table" and not animation_policy.is_effect_table(sub) then value = sub[name] end
        if not accept(value) then value = field[name] end
    end
    if not accept(value) then value = off end
    if not accept(value) and trigger then value = theme("animation_" .. trigger .. "_" .. name, name) end
    if not accept(value) and kind then value = theme("animation_" .. kind .. "_" .. name, name) end
    if not accept(value) then value = theme("animation_" .. name, name) end
    if accept(value) then return value end
end

function animation.duration(object, trigger, policy)
    local field = resolve_field(object, policy)
    local duration = policy and policy.once and policy.once[trigger]
    if duration == nil then
        if field == false then
            duration = 0
        elseif type(field) == "table" then
            local direct = field[trigger]
            if direct == false then
                duration = 0
            elseif type(direct) == "number" then
                duration = direct
            end
        end
    end
    if type(duration) ~= "number" then
        duration = resolve(field, trigger, policy and policy.kind, "duration", is_number,
            policy and policy.off and 0 or nil)
    end
    if type(duration) == "number" then return duration end
    return trigger == "layout" and animation.layout_duration or 0
end

function animation.easing(object, trigger, policy)
    local once = policy and policy.once
    if once and once._easing ~= nil then return once._easing end
    return resolve(resolve_field(object, policy), trigger, policy and policy.kind, "easing", is_set)
end

function animation.delay(object, trigger, policy)
    local once = policy and policy.once
    local delay = once and is_number(once._delay) and once._delay
        or resolve(resolve_field(object, policy), trigger, policy and policy.kind, "delay", is_number)
    return (delay or 0) + (policy and policy.stagger_delay or 0)
end

function animation.stagger(object, kind)
    return resolve(object_field(object), nil, kind, "stagger", is_number) or 0
end

-- The easing and delay of a word, left out at their defaults.
local function timing(word, object, trigger, policy)
    local easing = animation.easing(object, trigger, policy)
    if easing ~= nil and easing ~= "ease_out" then word.easing = easing end
    local delay = animation.delay(object, trigger, policy)
    if delay > 0 and word.duration > 0 then word.delay = delay end
end

-- The entrance and exit of a word. Neither is written with a zero duration.
local function effects(word, enter, exit, exit_duration)
    if enter and word.duration > 0 then word.enter = enter end
    if exit and exit_duration > 0 then word.exit, word.exit_duration = exit, exit_duration end
end

local entrances = setmetatable({}, {__mode = "k"})

local function entrance_value(field, name, direction)
    local value
    if type(field) == "table" then
        local direct = field[name]
        if direct == false or type(direct) == "string" or animation_policy.is_effect_table(direct) then
            value = direct
        elseif type(direct) == "table" then
            value = (name == "disappear" and direct.exit)
                or (direction == "exit" and (direct.exit or direct.enter))
                or direct.enter or direct.exit
        elseif name == "appear" then
            value = field.enter
        elseif name == "disappear" then
            value = field.exit
        elseif name == "tag" then
            value = direction == "exit" and field.exit or field.enter
        end
    end
    if field == false or value == false then return nil end
    if type(value) == "string" or type(value) == "table" then return value end
    value = theme("animation_" .. name, "enter")
    return (type(value) == "string" or type(value) == "table") and value or name == "tag" and "grow" or nil
end

local function same_value(a, b)
    if a == b then return true end
    if type(a) ~= "table" or type(b) ~= "table" then return false end
    for key, v in pairs(a) do
        if not same_value(v, b[key]) then return false end
    end
    for key in pairs(b) do
        if a[key] == nil then return false end
    end
    return true
end

-- field is the object's policy, read once by the caller.
local function entrance(object, field, name, direction)
    local value = entrance_value(field, name, direction)
    if type(value) ~= "table" then return value end
    local cached = entrances[object] or {}
    entrances[object] = cached
    local key_name = direction and (name .. ":" .. direction) or name
    local previous = cached[key_name]
    if not same_value(previous, value) then
        previous = animation_policy.copy(value)
        cached[key_name] = previous
    end
    return previous
end

function animation.has_effect(value, effect)
    if type(value) ~= "table" then value = {value} end
    if value[1] == "none" then return effect == "none" end
    local slide, size
    for _, word in ipairs(value) do
        if word == "collapse" then word = "grow" end
        if word == "slide_left" or word == "slide_right" or word == "slide_up" or word == "slide_down" then
            slide = slide or word
            if slide ~= word then word = nil end
        end
        if word == "grow" or word == "scale" or word == "scale_top" or word == "scale_bottom"
            or word == "scale_left" or word == "scale_right" then
            size = size or word
            if size ~= word then word = nil end
        end
        if word ~= "none" and word == effect then return true end
    end
    return false
end

function animation.word(object, trigger, extra)
    -- Reading a client's policy copies it, so it is read once.
    local field = object_field(object)
    local policy = {field = field, stagger_delay = extra and extra.stagger_delay}
    local configured = field ~= nil or animation.layout_duration > 0
        or type(beautiful.animation_duration) == "number"
        or entrance(object, field, "appear") ~= nil or entrance(object, field, "disappear") ~= nil
    for _, key in ipairs(client_duration_keys) do
        configured = configured or type(beautiful[key]) == "number"
    end
    if not configured and not seen[object] then return nil end
    local trigger_list = type(trigger) == "table" and trigger or {trigger}
    local duration, enter, arriving, chosen_trigger = 0, nil, false, trigger_list[1]
    for _, name in ipairs(trigger_list) do
        -- One element has one duration, so simultaneous box and border changes use the larger.
        local trigger_duration = animation.duration(object, name, policy)
        if trigger_duration > duration then
            duration = trigger_duration
            chosen_trigger = name
        end
        if name == "appear" or name == "tag" then
            arriving = true
            if trigger_duration > 0 then
                enter = entrance(object, field, name)
            end
        end
    end
    -- Installing a transition on an existing node starts from an empty box.
    -- Only an authored entrance may animate the first declaration.
    -- The word is the same with motion off. The frame snaps it and still
    -- emits animation::start and animation::end.
    if (arriving and not enter) or (not seen[object] and not enter) then
        duration = 0
    end
    seen[object] = true
    local props = (animation.duration(object, "focus", policy) > 0) and {"box", "border_color"} or "box"
    if type(field) == "table" and field.properties ~= nil then
        props = animation_policy.frame_properties(field.properties)
    end
    local word = {properties = props, duration = duration}
    effects(word, enter, entrance(object, field, "disappear"), animation.duration(object, "disappear", policy))
    timing(word, object, chosen_trigger, policy)
    local tag_duration = animation.duration(object, "tag", policy)
    local tag_exit = tag_duration > 0 and entrance(object, field, "tag", "exit")
    if tag_exit then word.tag_exit, word.tag_duration = tag_exit, tag_duration end
    return word
end

function animation.panel_word(object)
    local field = object_field(object)
    if field == false then return nil end
    local cfg = type(field) == "table" and animation_policy.flat(field) or nil
    local has_theme = type(beautiful.animation_panel_duration) == "number"
        or beautiful.animation_panel_enter ~= nil
        or beautiful.animation_panel_exit ~= nil
        or beautiful.animation_panel ~= nil
    if not cfg and not has_theme then return nil end

    -- The kind names the theme keys. A panel has no trigger of its own.
    local policy = {field = cfg, kind = "panel"}
    local duration = animation.duration(object, nil, policy)
    local enter = cfg and cfg.enter
    if enter == nil then enter = theme("animation_panel_enter", "enter") or theme("animation_panel", "enter") end
    local exit = cfg and cfg.exit
    if exit == nil then exit = theme("animation_panel_exit", "exit") or theme("animation_panel", "exit") end
    local props = cfg and cfg.properties
    if props == nil then props = theme("animation_panel_properties", "properties") end
    local word = {duration = duration}
    if props ~= nil then word.properties = animation_policy.frame_properties(props) end
    effects(word, enter, exit, cfg and type(cfg.exit_duration) == "number" and cfg.exit_duration or duration)
    if cfg and cfg.exit_order then word.exit_order = cfg.exit_order end
    timing(word, object, nil, policy)
    return word
end

local widget_seen = setmetatable({}, {__mode = "k"})
local no_settings = {}
-- Cached sorted property names and state key for each mapping table.
local mapping_keys = setmetatable({}, {__mode = "k"})

function animation.widget_word(object, mapping, policy)
    local info = mapping_keys[mapping]
    if not info then
        local names = {}
        for property in pairs(mapping) do names[#names + 1] = property end
        table.sort(names)
        info = {names = names, key = table.concat(names, ",")}
        mapping_keys[mapping] = info
    end
    local properties, seen_words, values, duration, configured = {}, {}, {}, 0, false
    local field = policy.field
    -- The caller builds the policy for this call. The kind names the theme keys.
    policy.kind = "widget"
    local chosen_prop = nil
    for _, property in ipairs(info.names) do
        local word = mapping[property]
        local named = animation_policy.has_property(field, policy.once, property, word)
        configured = configured or named
        if named then
            if not seen_words[word] then
                seen_words[word] = true
                properties[#properties + 1] = word
            end
            values[property] = {object[property]}
            local d = animation.duration(object, property, policy)
            if chosen_prop == nil or d > duration then
                duration = d
                chosen_prop = property
            end
        end
    end
    local cfg = type(field) == "table" and field or no_settings
    local enter, exit = cfg.enter or nil, cfg.exit or nil

    -- Unified `{ duration = N }` without explicit properties defaults to "box".
    if not configured and not enter and not exit
            and type(cfg.duration) == "number" and cfg.properties == nil
            and not animation_policy.names_property(cfg) then
        configured = true
        properties[1] = "box"
        duration = animation.duration(object, "box", policy)
    end
    if enter or exit then
        configured = true
        if duration == 0 then
            duration = animation.duration(object, "box", policy)
        end
    end

    local key = info.key
    local states = widget_seen[policy.item] or {}
    widget_seen[policy.item] = states
    local previous = states[key]
    if not configured and (not previous or not previous.configured) then
        states[key] = {configured = false}
        return nil
    end
    if #properties == 0 and not enter and not exit then
        properties, values = previous.properties, previous.values
        duration = previous.duration
        for property, value in pairs(values) do
            if object[property] ~= value[1] then duration = 0 end
        end
    end
    local exit_duration = type(cfg.exit_duration) == "number" and cfg.exit_duration or duration
    local first = not previous
    if (first and not enter) or policy.off then duration = 0 end
    local word = {duration = duration}
    -- A held record of a policy that had only enter or exit names no property.
    -- With the key left out the frame would ease the whole box.
    if #properties > 0 then word.properties = properties
    elseif not enter and not exit then word.properties = false end
    if first and not enter then word._first = true end
    effects(word, enter, exit, exit_duration)
    -- A later sibling takes the slot at once. Drawn in natural order it
    -- would cover the exit.
    if cfg.exit_order or word.exit then word.exit_order = cfg.exit_order or "above" end
    timing(word, object, chosen_prop, policy)
    states[key] = {properties = properties, values = values, duration = duration, configured = true}
    return word
end

return animation
