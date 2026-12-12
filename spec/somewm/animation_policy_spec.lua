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

    it("accepts visible beside flat settings and merges visible over flat keys", function()
        assert.is_true(policy.drawin {visible = {duration = 1, enter = "fade"}, duration = 2, enter = "grow"})
        local merged = policy.flat {duration = 0.3, enter = "grow", easing = "linear",
            visible = {enter = "fade", exit = "fade"}}
        assert.same({duration = 0.3, enter = "fade", exit = "fade", easing = "linear"}, merged)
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

    it("accepts geometry and bg property words and preserves caller words", function()
        assert.is_true(policy.client {duration = 0.2, properties = {"geometry", "border_color"}})
        assert.is_true(policy.client {duration = 0.2, properties = "geometry"})
        assert.is_true(policy.client {duration = 0.2, properties = "bg"})
        assert.is_true(policy.drawin {duration = 0.2, properties = "bg"})
        assert.is_true(policy.drawin {duration = 0.2, properties = {"geometry", "bg"}})
        assert.is_true(policy.drawin {visible = {duration = 0.2, properties = {"geometry", "bg"}}})
        assert.is_true(policy.widget {duration = 0.2, properties = "geometry"})
        assert.is_true(policy.widget {geometry = 0.2})

        local c_policy = {duration = 0.2, properties = {"geometry", "border_color"}}
        local stored, foreign = policy.prepare({}, c_policy, "client")
        assert.is_false(foreign)
        assert.same(c_policy, stored)

        local w_policy = {duration = 0.2, properties = "bg"}
        stored, foreign = policy.prepare({}, w_policy, "drawin")
        assert.is_false(foreign)
        assert.same(w_policy, stored)
    end)

    it("refuses keys outside each kind's read set", function()
        -- Client top level
        refused("client", {exit_order = "above"}, "exit_order")
        refused("client", {tag_exit = "fade"}, "tag_exit")
        refused("client", {exit_duration = "slow"}, "exit_duration")
        -- Client change triggers read only duration, easing, delay
        refused("client", {layout = {duration = 0.2, enter = "fade"}}, "layout.enter")
        refused("client", {layout = {duration = 0.2, exit = "fade"}}, "layout.exit")
        refused("client", {maximize = {duration = 0.2, properties = "box"}}, "maximize.properties")
        refused("client", {floating = {duration = 0.2, stagger = 0.1}}, "floating.stagger")
        refused("client", {focus = {duration = 0.2, exit_order = "above"}}, "focus.exit_order")
        -- Client entrance triggers read duration, easing, delay, enter, exit
        assert.is_true(policy.client {appear = {duration = 0.2, easing = "linear", delay = 0.1,
            enter = "fade", exit = "fade"}})
        assert.is_true(policy.client {disappear = {duration = 0.2, exit = "fade"}})
        assert.is_true(policy.client {tag = {duration = 0.2, enter = "fade", exit = "slide_left"}})
        refused("client", {appear = {duration = 0.2, properties = "box"}}, "appear.properties")
        refused("client", {disappear = {duration = 0.2, exit_order = "above"}}, "disappear.exit_order")
        refused("client", {tag = {duration = 0.2, tag_exit = "fade"}}, "tag.tag_exit")
        -- Wibox flat and visible
        refused("drawin", {stagger = 0.1}, "stagger")
        refused("drawin", {tag_duration = 1}, "tag_duration")
        refused("drawin", {tag_exit = "fade"}, "tag_exit")
        refused("drawin", {visible = {stagger = 0.1}}, "visible.stagger")
        refused("drawin", {visible = {visible = {duration = 1}}}, "visible.visible")
        refused("drawin", {visible = {tag_duration = "slow"}}, "visible.tag_duration")
        refused("drawin", {visible = {tag_exit = 123}}, "visible.tag_exit")
        -- Widget top level and property subtables
        refused("widget", {tag_exit = "fade"}, "tag_exit")
        assert.is_true(policy.widget {bg = {duration = 0.2, easing = "linear", delay = 0.1}})
        refused("widget", {bg = {duration = 0.2, enter = "fade"}}, "bg.enter")
        refused("widget", {bg = {duration = 0.2, exit = "fade"}}, "bg.exit")
        refused("widget", {bg = {duration = 0.2, exit_duration = 0.2}}, "bg.exit_duration")
        refused("widget", {bg = {duration = 0.2, exit_order = "above"}}, "bg.exit_order")
        refused("widget", {bg = {duration = 0.2, stagger = 0.1}}, "bg.stagger")
        refused("widget", {bg = {duration = 0.2, properties = "bg"}}, "bg.properties")
    end)

    it("warns once per object and key for v2.1.2 ignored keys while keeping the policy", function()
        package.loaded["gears.debug"] = package.loaded["gears.debug"] or require("gears.debug")
        local debug = package.loaded["gears.debug"]
        local saved, warnings = debug.print_warning, {}
        debug.print_warning = function(text) warnings[#warnings + 1] = text end

        local client_obj = {}
        assert.is_true(policy.client {layout = -1})
        local client_cfg = {duration = 0.2, tag_duration = 1, exit_duration = 1, layot = 0.3}
        local stored, foreign = policy.prepare(client_obj, client_cfg, "client")
        assert.is_false(foreign)
        assert.same(client_cfg, stored)
        -- Reassigning the same ignored keys on the same object does not warn again.
        policy.prepare(client_obj, {duration = 0.3, tag_duration = 2, layot = 0.4}, "client")
        -- A new ignored key on the same object warns once.
        policy.prepare(client_obj, {duration = 0.3, extra_num = 1}, "client")
        -- A different object warns once for its own ignored keys.
        local client_obj2 = {}
        policy.prepare(client_obj2, {duration = 0.2, tag_duration = 1}, "client")

        local bar_obj = {}
        local bar_cfg = {visible = {duration = 0.2, enter = "fade", tag_duration = 1, tag_exit = "fade"}}
        local bar_stored, bar_foreign = policy.prepare(bar_obj, bar_cfg, "drawin")
        assert.is_false(bar_foreign)
        assert.same(bar_cfg, bar_stored)
        policy.prepare(bar_obj, bar_cfg, "drawin")

        debug.print_warning = saved

        assert.equals(7, #warnings)
        assert.truthy(warnings[1]:find("animation.exit_duration is ignored", 1, true))
        assert.truthy(warnings[2]:find("animation.layot is ignored", 1, true))
        assert.truthy(warnings[3]:find("animation.tag_duration is ignored", 1, true))
        assert.truthy(warnings[4]:find("animation.extra_num is ignored", 1, true))
        assert.truthy(warnings[5]:find("animation.tag_duration is ignored", 1, true))
        assert.truthy(warnings[6]:find("animation.visible.tag_duration is ignored", 1, true))
        assert.truthy(warnings[7]:find("animation.visible.tag_exit is ignored", 1, true))
    end)

    it("accepts effect value tables and refuses out-of-range, empty, or mixed forms", function()
        -- Accepted forms across drawin, widget, client and theme
        assert.is_true(policy.drawin {duration = 0.2, enter = {opacity = 0, scale = 0.95}, exit = {opacity = 0}})
        assert.is_true(policy.drawin {duration = 0.25, enter = {"slide_left", opacity = 0}})
        assert.is_true(policy.drawin {visible = {duration = 0.2, enter = {"scale_top", scale = 0.9}, exit = {offset = {x = -10, y = 20}}}})
        assert.is_true(policy.drawin {duration = 0.2, enter = {opacity = 1}, exit = {scale = 1}})
        assert.is_true(policy.drawin {duration = 0.2, enter = {offset = {x = 0, y = 0}}, exit = {offset = {y = 0}}})
        assert.is_true(policy.widget {duration = 0.15, enter = {opacity = 0, offset = {y = 6}}})
        assert.is_true(policy.client {appear = {opacity = 0, scale = 0.9}, duration = 0.2})
        assert.is_true(policy.client {disappear = {"fade", opacity = 0.5}, tag = {"scale_top", scale = 0.9}})
        assert.is_true(policy.client {duration = 0.2, enter = {opacity = 0, scale = 0.95}, exit = {offset = {x = 12}}})
        assert.is_true(policy.client {appear = {duration = 0.2, enter = {opacity = 0.5}, exit = {offset = {y = 8}}}})
        assert.is_true(policy.transition_field("enter", {opacity = 0, scale = 0.95}, true))
        assert.is_true(policy.transition_field("exit", {"slide_left", opacity = 0}, true))

        -- Preserves exact table structure including nested offset without aliasing
        local input = {duration = 0.15, enter = {opacity = 0, offset = {y = 6}}}
        local stored, foreign = policy.prepare({}, input, "widget")
        assert.is_false(foreign)
        assert.same(input, stored)
        assert.are_not.equal(input.enter.offset, stored.enter.offset)

        -- Refusals: out-of-range scale and opacity
        refused("drawin", {duration = 0.2, enter = {scale = 1.5}}, "enter")
        refused("drawin", {duration = 0.2, enter = {scale = -0.1}}, "enter")
        refused("drawin", {duration = 0.2, enter = {scale = 0 / 0}}, "enter")
        refused("drawin", {duration = 0.2, enter = {opacity = -1}}, "enter")
        refused("drawin", {duration = 0.2, enter = {opacity = 1.5}}, "enter")
        refused("drawin", {duration = 0.2, enter = {opacity = 0 / 0}}, "enter")
        refused("client", {appear = {scale = 1.5}}, "appear")
        refused("widget", {duration = 0.2, exit = {opacity = -1}}, "exit")

        -- Refusals: bad offset
        refused("drawin", {duration = 0.2, enter = {offset = 6}}, "enter")
        refused("drawin", {duration = 0.2, enter = {offset = {}}}, "enter")
        refused("drawin", {duration = 0.2, enter = {offset = {z = 6}}}, "enter")
        refused("drawin", {duration = 0.2, enter = {offset = {x = math.huge}}}, "enter")
        refused("drawin", {duration = 0.2, enter = {offset = {y = 0 / 0}}}, "enter")
        refused("drawin", {duration = 0.2, enter = {offset = setmetatable({y = 6}, {})}}, "enter")

        -- Refusals: empty effect tables
        refused("drawin", {duration = 0.2, enter = {}}, "enter")
        refused("drawin", {duration = 0.2, exit = {}}, "exit")
        refused("widget", {duration = 0.2, enter = {}}, "enter")
        refused("client", {appear = {}}, "appear")
        refused("client", {disappear = {}}, "disappear")
        refused("client", {tag = {}}, "tag")

        -- Refusals: trigger settings mixed with effect keys under appear/disappear/tag
        refused("client", {appear = {opacity = 0, duration = 0.2}}, "appear")
        refused("client", {appear = {"fade", duration = 0.2}}, "appear")
        refused("client", {disappear = {scale = 0.9, delay = 0.1}}, "disappear")
        refused("client", {tag = {offset = {y = 6}, easing = "linear"}}, "tag")
        refused("client", {appear = {opacity = 0, enter = "fade"}}, "appear")
        refused("client", {appear = {duration = 0.2, enter = {scale = 1.5}}}, "appear.enter")
    end)
end)
