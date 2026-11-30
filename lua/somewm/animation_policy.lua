local policy = {}
local warned = setmetatable({}, {__mode = "k"})

local function plain(value)
    return type(value) == "table" and getmetatable(value) == nil
end

-- The words widget.c reads. A word it does not know animates nothing there,
-- so a policy that names one is refused here, where the warning names the key.
local effects = {none = true, grow = true, collapse = true, fade = true,
    slide_left = true, slide_right = true, slide_up = true, slide_down = true,
    scale = true, scale_top = true, scale_bottom = true, scale_left = true, scale_right = true}
local orders = {underneath = true, natural = true, above = true}
-- A client or a wibox hands its properties to the frame as written. A widget
-- or a ui.box names its own properties, which its describer maps.
local frame_properties = {box = true, position = true, x = true, y = true, size = true,
    width = true, height = true, background = true, border_color = true, border_width = true,
    border = true, fg = true, opacity = true, corner_radius = true}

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

local function effect_words(setting)
    return setting == false or words(setting, effects)
end

-- Every transition setting and what makes its value valid. frame is true for
-- a client or a wibox.
local settings = {
    duration = nonneg, exit_duration = nonneg, tag_duration = nonneg,
    delay = nonneg, stagger = nonneg,
    easing = policy.valid_easing,
    enter = effect_words, exit = effect_words, tag_exit = effect_words,
    properties = function(setting, frame)
        return setting == false or words(setting, frame and frame_properties or nil)
    end,
    exit_order = function(setting) return orders[setting] == true end,
}

function policy.is_transition_key(name)
    return settings[name] ~= nil or name == "_easing" or name == "_delay"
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

-- The loop every kind shares. It returns false and the key that is not valid,
-- for the warning. other judges a key that is not a transition setting.
local function validate(value, frame, other)
    if not plain(value) then return false end
    for key, setting in pairs(value) do
        if type(key) ~= "string" then return false, tostring(key) end
        local ok, name = policy.transition_field(key, setting, frame)
        if ok == nil then ok, name = other(key, setting) end
        if not ok then return false, name and key .. "." .. name or key end
    end
    return true
end

local function no_other() return false end

local function transition_table(value, frame)
    return validate(value, frame, no_other)
end

-- A widget key names a property: a duration, or a table of settings.
local function widget_key(_, setting)
    if type(setting) == "number" then return true end
    if not plain(setting) or next(setting) == nil then return false end
    return transition_table(setting)
end

local client_entrances = {appear = true, disappear = true, tag = true}
local client_changes = {layout = true, maximize = true, floating = true, focus = true}
-- Every trigger a client policy can name.
policy.client_triggers = {}
for _, names in ipairs {client_changes, client_entrances} do
    for name in pairs(names) do table.insert(policy.client_triggers, name) end
end

local function client_key(key, setting)
    if type(setting) == "number" then return true end
    if not client_entrances[key] and not client_changes[key] then return false end
    if setting == false or (client_entrances[key] and words(setting, effects)) then return true end
    return transition_table(setting, true)
end

local function drawin_key(key, setting)
    if key == "visible" then return transition_table(setting, true) end
    return false
end

function policy.widget(value)
    return validate(value, false, widget_key)
end

function policy.client(value)
    return validate(value, true, client_key)
end

function policy.drawin(value)
    local valid, reason = validate(value, true, drawin_key)
    if not valid then return false, reason end
    -- The settings sit in visible or beside it. With both, one set would be
    -- dropped without a word.
    if value.visible ~= nil then
        for key in pairs(value) do
            if key ~= "visible" then return false, key .. " beside visible" end
        end
    end
    return true
end

function policy.has_property(field, once, prop, word)
    if once and once[prop] ~= nil then return true end
    if type(field) ~= "table" then return false end
    if field[prop] ~= nil then return field[prop] ~= false end
    local props = field.properties
    if type(props) == "string" then return props == prop or props == word end
    if type(props) == "table" then
        for _, p in ipairs(props) do
            if p == prop or p == word then return true end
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

function policy.prepare(object, value, kind)
    assert(value == nil or value == false or type(value) == "table", "animation must be a table or false")
    if type(value) == "table" then
        local valid, reason = policy[kind](value)
        if not valid then
            policy.warn(object, reason)
            return value, true
        end
    end
    return policy.copy(value), false
end

return policy
