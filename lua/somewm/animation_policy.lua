local policy = {}
local warned = setmetatable({}, {__mode = "k"})
local warned_ignored = setmetatable({}, {__mode = "k"})

local function plain(value)
    return type(value) == "table" and getmetatable(value) == nil
end

-- The words widget.c reads. A word it does not know animates nothing there,
-- so a policy that names one is refused here, where the warning names the key.
local effects = {none = true, grow = true, collapse = true, fade = true,
    slide_left = true, slide_right = true, slide_up = true, slide_down = true,
    scale = true, scale_top = true, scale_bottom = true, scale_left = true, scale_right = true}
local orders = {underneath = true, natural = true, above = true}
-- A client or a wibox hands its properties to the frame as written, after
-- translating user-facing aliases. A widget or a ui.box names its own
-- properties, which its describer maps.
local frame_properties = {box = true, geometry = true, position = true, x = true, y = true,
    size = true, width = true, height = true, background = true, bg = true,
    border_color = true, border_width = true, border = true, fg = true, opacity = true,
    corner_radius = true}
local property_aliases = {geometry = "box", bg = "background"}

function policy.frame_properties(value)
    if type(value) == "string" then return property_aliases[value] or value end
    if type(value) ~= "table" then return value end
    local out = {}
    for i = 1, #value do out[i] = property_aliases[value[i]] or value[i] end
    return out
end

local function words(value, allowed)
    if type(value) == "string" then return not allowed or allowed[value] == true end
    if not plain(value) then return false end
    local count = 0
    for key, word in pairs(value) do
        if type(key) ~= "number" or key < 1 or key % 1 ~= 0 or type(word) ~= "string"
                or (allowed and not allowed[word]) then
            return false
        end
        count = count + 1
    end
    for i = 1, count do if rawget(value, i) == nil then return false end end
    return count > 0
end

local named_easings = {
    ease_out = true,
    ease_in = true,
    ease_in_out = true,
    linear = true,
}

function policy.valid_easing(value)
    if type(value) == "string" then return named_easings[value] == true end
    if type(value) == "function" then return true end
    if not plain(value) then return false end
    local count = 0
    for key, v in pairs(value) do
        if type(key) ~= "number" or key < 1 or key > 4 or key % 1 ~= 0 or type(v) ~= "number" then
            return false
        end
        if v ~= v or v == math.huge or v == -math.huge then return false end
        count = count + 1
    end
    if count ~= 4 then return false end
    return value[1] >= 0 and value[1] <= 1 and value[3] >= 0 and value[3] <= 1
end

local function nonneg(v)
    return type(v) == "number" and v >= 0 and v == v and v ~= math.huge
end

local function finite(v)
    return type(v) == "number" and v == v and v ~= math.huge and v ~= -math.huge
end

local function unit(v)
    return type(v) == "number" and v >= 0 and v <= 1 and v == v
end

local function valid_offset(v)
    if not plain(v) or next(v) == nil then return false end
    for k, n in pairs(v) do
        if (k ~= "x" and k ~= "y") or not finite(n) then return false end
    end
    return true
end

local function valid_effect(value)
    if type(value) == "string" then return effects[value] == true end
    if not plain(value) or next(value) == nil then return false end
    local count = 0
    for key, v in pairs(value) do
        if type(key) == "number" then
            if key < 1 or key % 1 ~= 0 or type(v) ~= "string" or not effects[v] then
                return false
            end
            count = count + 1
        elseif key == "opacity" or key == "scale" then
            if not unit(v) then return false end
        elseif key == "offset" then
            if not valid_offset(v) then return false end
        else
            return false
        end
    end
    for i = 1, count do if rawget(value, i) == nil then return false end end
    return true
end

function policy.is_effect_table(value)
    if type(value) ~= "table" then return false end
    if value[1] ~= nil or value.opacity ~= nil or value.scale ~= nil or value.offset ~= nil then
        return true
    end
    for key in pairs(value) do
        if type(key) == "number" then return true end
    end
    return false
end

local function effect_words(setting)
    return setting == false or valid_effect(setting)
end

-- Every transition setting and what makes its value valid. frame is true for
-- a client or a wibox.
local settings = {
    duration = nonneg, exit_duration = nonneg,
    delay = nonneg, stagger = nonneg,
    easing = policy.valid_easing,
    enter = effect_words, exit = effect_words,
    properties = function(setting, frame)
        return setting == false or words(setting, frame and frame_properties or nil)
    end,
    exit_order = function(setting) return orders[setting] == true end,
}

local timing_keys = {duration = true, easing = true, delay = true}
local client_entrance_keys = {duration = true, easing = true, delay = true, enter = true, exit = true}
local client_keys = {duration = true, easing = true, delay = true, stagger = true,
    properties = true, enter = true, exit = true}
local drawin_keys = {duration = true, easing = true, delay = true, enter = true, exit = true,
    exit_duration = true, exit_order = true, properties = true}
local widget_keys = {duration = true, easing = true, delay = true, stagger = true,
    properties = true, enter = true, exit = true, exit_duration = true, exit_order = true}

function policy.is_transition_key(name)
    return widget_keys[name] ~= nil or name == "_easing" or name == "_delay"
end

-- Whether a policy table has a key that names a property or a trigger.
function policy.names_property(field)
    if type(field) ~= "table" then return false end
    for key in pairs(field) do
        if not policy.is_transition_key(key) then return true end
    end
    return false
end

-- Whether a transition setting is valid, or nil when the name is not one.
function policy.transition_field(name, setting, frame)
    local valid = settings[name]
    if valid then return valid(setting, frame) end
end

-- The loop every kind shares. It returns true and any ignored keys, or false
-- and the key that is not valid for the warning. allowed names the transition
-- settings read in this table; other judges keys outside allowed.
local function validate(value, allowed, frame, other)
    if not plain(value) then return false end
    local ignored
    for key, setting in pairs(value) do
        if type(key) ~= "string" then return false, tostring(key) end
        local ok, extra
        if allowed[key] then
            ok = settings[key](setting, frame)
        elseif other then
            ok, extra = other(key, setting)
        else
            ok = false
        end
        if ok == "ignored" then
            ignored = ignored or {}
            ignored[#ignored + 1] = key
        elseif ok == true then
            if extra then
                ignored = ignored or {}
                for _, sub in ipairs(extra) do
                    ignored[#ignored + 1] = key .. "." .. sub
                end
            end
        else
            return false, extra and key .. "." .. extra or key
        end
    end
    if ignored then table.sort(ignored) end
    return true, ignored
end

-- A widget key names a property: a duration, or a table of timing settings.
local function widget_key(_, setting)
    if type(setting) == "number" then return true end
    if not plain(setting) or next(setting) == nil then return false end
    return validate(setting, timing_keys, false)
end

local client_entrances = {appear = true, disappear = true, tag = true}
local client_changes = {layout = true, maximize = true, floating = true, focus = true}
-- Every trigger a client policy can name.
policy.client_triggers = {}
for _, names in ipairs {client_changes, client_entrances} do
    for name in pairs(names) do table.insert(policy.client_triggers, name) end
end

local function client_key(key, setting)
    if not client_entrances[key] and not client_changes[key] then
        if type(setting) == "number" then return "ignored" end
        return false
    end
    if type(setting) == "number" or setting == false then return true end
    if client_entrances[key] then
        if type(setting) == "string" then return effects[setting] == true end
        if not plain(setting) or next(setting) == nil then return false end
        if policy.is_effect_table(setting) then return valid_effect(setting) end
        return validate(setting, client_entrance_keys, true)
    end
    return validate(setting, timing_keys, true)
end

local function drawin_visible_other(key, setting)
    if key == "tag_duration" then return type(setting) == "number" and "ignored" or false end
    if key == "tag_exit" then return words(setting) and "ignored" or false end
    return false
end

local function drawin_key(key, setting)
    if key == "visible" then return validate(setting, drawin_keys, true, drawin_visible_other) end
    return false
end

function policy.widget(value)
    return validate(value, widget_keys, false, widget_key)
end

function policy.client(value)
    return validate(value, client_keys, true, client_key)
end

function policy.drawin(value)
    return validate(value, drawin_keys, true, drawin_key)
end

-- animation.visible holds settings beside flat ones. Values inside visible
-- win over the same flat key, producing one table for the word builder.
function policy.flat(field)
    if type(field) ~= "table" or type(field.visible) ~= "table" then return field end
    local merged = {}
    for key, setting in pairs(field) do merged[key] = setting end
    merged.visible = nil
    for key, setting in pairs(field.visible) do merged[key] = setting end
    return merged
end

local function matches_property(entry, prop, word)
    local resolved = property_aliases[entry] or entry
    return entry == prop or entry == word or resolved == prop or resolved == word
end

function policy.has_property(field, once, prop, word)
    if once and once[prop] ~= nil then return true end
    if type(field) ~= "table" then return false end
    if field[prop] ~= nil then return field[prop] ~= false end
    local props = field.properties
    if type(props) == "string" then return matches_property(props, prop, word) end
    if type(props) == "table" then
        for _, p in ipairs(props) do
            if matches_property(p, prop, word) then return true end
        end
    end
    return false
end

function policy.prepare_once(values, apply)
    assert(type(values) == "table" and nonneg(values.duration),
        "animate requires a nonnegative duration")
    if values.delay ~= nil then
        assert(nonneg(values.delay), "animate delay must be a nonnegative number")
    end
    if values.easing ~= nil then
        assert(policy.valid_easing(values.easing), "animate easing is invalid")
    end
    local pending = {_easing = values.easing, _delay = values.delay}
    for key, value in pairs(values) do
        if key ~= "duration" and key ~= "easing" and key ~= "delay" then
            pending[key] = values.duration
            apply(key, value)
        end
    end
    return pending
end

-- Only validated policies reach this copy; nested values are effect lists,
-- bezier tables, easing functions, or transition subtables, never config-owned objects.
function policy.copy(value)
    if type(value) ~= "table" then return value end
    local copy = {}
    for key, setting in pairs(value) do copy[key] = policy.copy(setting) end
    return copy
end

-- Warns once for each object. reason is the key a validator returned, or nil
-- for a table that is no policy at all.
function policy.warn(object, reason)
    if warned[object] then return end
    warned[object] = true
    local text = reason and "animation." .. reason .. " is not valid" or "animation is not a policy"
    require("gears.debug").print_warning("wibox.clay: " .. tostring(object) .. " " .. text
        .. "; the value is kept and the object animates nothing")
end

-- Warns once per object and key for a setting accepted for compatibility
-- that nothing reads.
function policy.warn_ignored(object, key)
    local seen = warned_ignored[object]
    if seen and seen[key] then return end
    if not seen then
        seen = {}
        warned_ignored[object] = seen
    end
    seen[key] = true
    require("gears.debug").print_warning("wibox.clay: " .. tostring(object)
        .. " animation." .. key .. " is ignored")
end

function policy.prepare(object, value, kind)
    assert(value == nil or value == false or type(value) == "table", "animation must be a table or false")
    if type(value) == "table" then
        local valid, info = policy[kind](value)
        if not valid then
            policy.warn(object, info)
            return value, true
        end
        if info then
            for _, key in ipairs(info) do
                policy.warn_ignored(object, key)
            end
        end
    end
    return policy.copy(value), false
end

return policy
