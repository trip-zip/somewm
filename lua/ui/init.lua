local focused = require("awful.screen").focused
local construct = node._box
local beautiful = require("beautiful")

local ui = {}
local animation = require("somewm.animation")
local animation_policy = require("somewm.animation_policy")
local pending = setmetatable({}, {__mode = "k"})
local mapping = {x = "x", y = "y", position = "position", width = "width", height = "height",
    size = "size", box = "box", bg = "background", border_color = "border_color",
    border_width = "border_width", opacity = "opacity", fg = "fg"}

function ui._animation_policy(value)
    assert(value == nil or value == false or type(value) == "table",
        "ui.box animation must be a table or false")
    if type(value) == "table" then
        assert(getmetatable(value) == nil, "ui.box animation requires a plain table")
        for key, setting in pairs(value) do
            if key == "visible" then
                assert(animation_policy.drawin {visible = setting}, "ui.box animation.visible: invalid transition")
            else
                local ok = animation_policy.transition_field(key, setting)
                if ok ~= nil then
                    assert(ok, "ui.box animation." .. key .. ": invalid value")
                else
                    assert(mapping[key], "ui.box animation: unknown word " .. tostring(key))
                    local valid = (type(setting) == "number" and setting >= 0)
                        or (type(setting) == "table" and animation_policy.widget {[key] = setting})
                    assert(valid, "ui.box animation." .. key .. ": invalid duration")
                end
            end
        end
    end
    return animation_policy.copy(value)
end

function ui._animation_copy(value)
    return animation_policy.copy(value)
end

function ui._animate(box, values)
    pending[box] = animation_policy.prepare_once(values, function(key, value)
        box[key] = value
    end)
end

function ui._get_animation(box) return box.animation end
function ui._set_animation(box, value) box.animation = value end

local visible_keys = {"visible", "enter", "exit", "exit_duration", "exit_order"}

-- Whether a policy says how the box enters or leaves. Only a screen box can.
function ui._animation_visible(value)
    if type(value) ~= "table" then return false end
    for _, key in ipairs(visible_keys) do
        if value[key] ~= nil then return true end
    end
    return false
end

-- animation.visible holds the settings a flat table holds beside its
-- properties, so one table reaches the word builder either way.
local function flat(field)
    if type(field) ~= "table" or type(field.visible) ~= "table" then return field end
    local merged = {}
    for key, setting in pairs(field) do merged[key] = setting end
    merged.visible = nil
    for key, setting in pairs(field.visible) do merged[key] = setting end
    return merged
end

function ui._animation_word(args)
    local box = args.box
    local once = pending[box]
    pending[box] = nil
    local field = flat(box.animation)
    local word = animation.widget_word(box, mapping,
        {field = field, once = once, off = args.off, item = box})
    if word and type(field) == "table" and (field.enter or field.exit) then
        -- A screen box leaves where it stands, as a wibox does.
        if not field.exit_order then word.exit_order = nil end
        -- The entrance and exit run for the table's duration, on the first
        -- declaration too and beside a property with a shorter one.
        if type(field.duration) == "number" and not args.off then
            word.duration = math.max(word.duration, field.duration)
        end
    end
    local result = {transition = word}
    -- A word with only enter or exit names no properties.
    if word and word.properties then
        local properties = {}
        for _, property in ipairs(word.properties) do
            -- The frame drops an axis this result does not name.
            if property == "x" or property == "y" then
                result[property] = true
                properties[#properties + 1] = "position"
            else
                if property == "position" or property == "box" then
                    result.x, result.y = true, true
                end
                properties[#properties + 1] = property
            end
        end
        word.properties = properties
    end
    return result
end

function ui.box(args)
    return construct(args, focused(), {fg = beautiful.fg_normal, font = beautiful.font})
end

function ui._font(name)
    local desc = beautiful.get_font(name):copy()
    if not desc:get_size_is_absolute() then
        desc:set_absolute_size(desc:get_size() * beautiful.xresources.get_dpi() / 72)
    end
    return desc:to_string()
end

function ui._image(value)
    local object, vector
    if type(value) == "string" and value:find("<svg", 1, true) then
        object = require("wibox.widget.imagebox")._load_rsvg_handle(value)
        vector = true
    else
        object = require("gears.surface").load_uncached(value)
    end
    assert(object, "ui.box image: could not load image")
    local dim = vector and object:get_dimensions() or object
    assert(dim.width > 0 and dim.height > 0, "ui.box image: empty image")
    return {object = object, native = object._native, vector = vector,
        width = dim.width, height = dim.height}
end

return ui
