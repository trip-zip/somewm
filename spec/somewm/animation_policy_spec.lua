describe("somewm.animation_policy", function()
    local policy = require("somewm.animation_policy")

    local function refused(kind, value, key)
        local valid, reason = policy[kind](value)
        assert.is_false(valid)
        assert.equals(key, reason)
    end

    it("accepts the flat and the visible wibox shapes", function()
        assert.is_true(policy.drawin {duration = 1, enter = "fade", exit = {"fade", "slide_up"},
            exit_order = "above", properties = {"box", "background"}, easing = "linear", delay = 0})
        assert.is_true(policy.drawin {visible = {duration = 1, enter = "scale_top", exit = false}})
    end)

    it("refuses a wibox table the frame cannot read and names the key", function()
        refused("drawin", {duration = 1, enter = "wobble"}, "enter")
        refused("drawin", {duration = 1, exit = {"fade", "wobble"}}, "exit")
        refused("drawin", {duration = 1, exit_order = "sideways"}, "exit_order")
        refused("drawin", {duration = 1, properties = "shininess"}, "properties")
        refused("drawin", {duration = 1, easing = "bouncy"}, "easing")
        refused("drawin", {duration = 1, delay = -1}, "delay")
        refused("drawin", {duration = 1, wobble = 3}, "wobble")
        refused("drawin", {visible = {duration = 1, enter = "wobble"}}, "visible.enter")
        refused("drawin", setmetatable({duration = 1}, {}), nil)
    end)

    it("refuses visible beside flat settings", function()
        refused("drawin", {visible = {duration = 1}, duration = 2}, "duration beside visible")
    end)

    it("checks a widget's effect words and leaves its property names open", function()
        assert.is_true(policy.widget {duration = 1, enter = "fade", properties = "forced_width"})
        assert.is_true(policy.widget {bg = 1, fg = {duration = 1, easing = "ease_in"}})
        refused("widget", {duration = 1, enter = "wobble"}, "enter")
        refused("widget", {duration = 1, exit_order = "sideways"}, "exit_order")
        refused("widget", {bg = {duration = 1, easing = "bouncy"}}, "bg.easing")
        refused("widget", {bg = {}}, "bg")
    end)

    it("checks a client's entrances, triggers and property words", function()
        assert.is_true(policy.client {appear = {"fade", "grow"}, disappear = "slide_left",
            tag = {duration = 1, enter = "scale"}, layout = {duration = 1, easing = "linear"},
            maximize = 0.2, focus = false, properties = "box"})
        refused("client", {appear = "wobble"}, "appear")
        refused("client", {tag = {enter = "wobble"}}, "tag.enter")
        refused("client", {layout = "fade"}, "layout")
        refused("client", {properties = "shininess"}, "properties")
        refused("client", {wobble = false}, "wobble")
    end)

    it("keeps a refused table and copies a valid one", function()
        package.loaded["gears.debug"] = package.loaded["gears.debug"] or require("gears.debug")
        local debug = package.loaded["gears.debug"]
        local saved, warnings = debug.print_warning, {}
        debug.print_warning = function(text) warnings[#warnings + 1] = text end
        local object = {}
        local bad = {duration = 1, enter = "wobble"}
        local stored, foreign = policy.prepare(object, bad, "drawin")
        assert.equals(bad, stored)
        assert.is_true(foreign)
        policy.prepare(object, bad, "drawin")
        local good = {duration = 1, enter = "fade"}
        stored, foreign = policy.prepare(object, good, "drawin")
        debug.print_warning = saved
        assert.are_not.equal(good, stored)
        assert.same(good, stored)
        assert.is_false(foreign)
        assert.equals(1, #warnings)
        assert.truthy(warnings[1]:find("animation.enter is not valid", 1, true))
    end)
end)
