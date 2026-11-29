---------------------------------------------------------------------------
-- Tests for the icon name lookup of wibox.widget.systray_icon
---------------------------------------------------------------------------

local object = require("gears.object")
local beautiful = require("beautiful")

-- Count lookups through menubar.icon_theme. `found` maps icon names to
-- the path the theme returns; other names are misses.
local lookups = 0
local found = {}
local icon_theme_mock = setmetatable({}, {
    __call = function(_, theme_name)
        return {
            find_icon_path = function(_, icon_name, size)
                lookups = lookups + 1
                assert.is_number(size)
                return found[theme_name .. "/" .. icon_name]
            end,
        }
    end,
})

describe("wibox.widget.systray_icon icon name lookup", function()
    local systray_icon
    local mocked = {"menubar.icon_theme", "awful.systray", "awful.tooltip"}
    local saved = {}

    setup(function()
        for _, name in ipairs(mocked) do
            saved[name] = package.loaded[name]
        end
        package.loaded["menubar.icon_theme"] = icon_theme_mock
        -- No pixmap surface, so the widget falls back to the icon name.
        package.loaded["awful.systray"] = { get_icon_surface = function() end }
        package.loaded["awful.tooltip"] = function() return {} end
        package.loaded["wibox.widget.systray_icon"] = nil
        systray_icon = require("wibox.widget.systray_icon")
    end)

    teardown(function()
        for _, name in ipairs(mocked) do
            package.loaded[name] = saved[name]
        end
        package.loaded["wibox.widget.systray_icon"] = nil
        beautiful.icon_theme = nil
    end)

    before_each(function()
        lookups = 0
        found = {}
        beautiful.icon_theme = nil
    end)

    local function new_item(icon_name)
        local item = object()
        item.icon_name = icon_name
        return item
    end

    local function set_icon_name(item, icon_name)
        item.icon_name = icon_name
        item:emit_signal("property::icon_name")
        item:emit_signal("property::icon")
    end

    it("looks up a missing icon only once", function()
        local item = new_item("nm-stage03-connecting01-secure")
        local w = systray_icon(item)
        assert.is_nil(w._private.current_icon)
        assert.is_equal(1, lookups)

        -- An animated icon sends the same names again and again.
        for _ = 1, 10 do
            set_icon_name(item, "nm-stage03-connecting01-secure")
        end
        assert.is_nil(w._private.current_icon)
        assert.is_equal(1, lookups)
    end)

    it("shares the cache between widgets", function()
        systray_icon(new_item("shared-missing-icon"))
        systray_icon(new_item("shared-missing-icon"))
        assert.is_equal(1, lookups)
    end)

    it("reuses a found path while the file exists", function()
        local path = os.tmpname()
        found["hicolor/found-icon"] = path

        local item = new_item("found-icon")
        local w = systray_icon(item)
        set_icon_name(item, "found-icon")
        assert.is_equal(path, w._private.current_icon)
        assert.is_equal(1, lookups)

        -- Once the file is gone, the theme is asked again.
        os.remove(path)
        found["hicolor/found-icon"] = nil
        set_icon_name(item, "found-icon")
        assert.is_nil(w._private.current_icon)
        assert.is_equal(2, lookups)
    end)

    it("looks up again for another icon theme or size", function()
        local item = new_item("themed-icon")
        local w = systray_icon(item)
        assert.is_equal(1, lookups)

        beautiful.icon_theme = "Papirus"
        set_icon_name(item, "themed-icon")
        assert.is_equal(2, lookups)

        w:set_forced_size(16)
        assert.is_equal(3, lookups)
    end)
end)
