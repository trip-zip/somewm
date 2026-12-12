describe("somewm.animation", function()
    local animation, theme, saved_theme, saved_alias
    before_each(function()
        saved_theme = package.loaded.beautiful
        saved_alias = package.loaded["somewm.layout_animation"]
        theme = {}
        package.loaded.beautiful = theme
        package.loaded["somewm.animation"] = nil
        package.loaded["somewm.layout_animation"] = nil
        animation = require("somewm.animation")
    end)
    after_each(function()
        package.loaded.beautiful = saved_theme
        package.loaded["somewm.layout_animation"] = saved_alias
        package.loaded["somewm.animation"] = nil
    end)
    local function settled(object, trigger)
        animation.word(object, trigger)
        return animation.word(object, trigger)
    end
    it("omits unconfigured client records at zero layout duration", function()
        assert.equals(0, animation.layout_duration)
        assert.is_nil(animation.word({}, "layout"))
    end)
    it("snaps the first configured declaration even after unconfigured calls", function()
        local object = {}
        assert.is_nil(animation.word(object, "layout"))
        theme.animation_duration = 0.4
        assert.same({properties = {"box", "border_color"}, duration = 0, tag_exit = "grow", tag_duration = 0.4}, animation.word(object, "layout"))
        assert.equals(0.4, animation.word(object, "layout").duration)
    end)
    it("reads object overrides ahead of both theme levels", function()
        theme.animation_duration, theme.animation_layout_duration = 0.5, 0.4
        assert.equals(0.2, settled({animation = {layout = 0.2}}, "layout").duration)
        assert.equals(0, settled({animation = false}, "layout").duration)
    end)
    it("animates nothing on a client whose policy was refused, theme defaults included", function()
        theme.animation_duration, theme.animation_appear = 0.5, "fade"
        local object = {animation = {layout = "slow"}, _private = {animation_foreign = true}}
        local word = settled(object, "layout")
        assert.equals(0, word.duration)
        assert.is_nil(word.tag_exit)
        assert.is_nil(word.exit)
        assert.is_nil(animation.word(object, "appear").enter)
    end)
    it("reads each trigger and theme default on every call", function()
        theme.animation_duration = 0.5
        for _, trigger in ipairs({"layout", "maximize", "floating", "focus"}) do
            local object = {animation = {}}
            assert.equals(0.5, settled(object, trigger).duration)
            theme["animation_" .. trigger .. "_duration"] = 0.3
            assert.equals(0.3, animation.word(object, trigger).duration)
            theme["animation_" .. trigger .. "_duration"] = 0.7
            assert.equals(0.7, animation.word(object, trigger).duration)
        end
    end)
    it("uses the layout duration without the alias below theme keys", function()
        local object = {}
        animation.layout_duration = 0.3
        assert.equals(0, animation.word(object, "layout").duration)
        assert.equals(0.3, animation.word(object, "layout").duration)
        theme.animation_layout_duration = 0.4
        assert.equals(0.4, animation.word(object, "layout").duration)
        theme.animation_layout_duration = nil
        animation.layout_duration = 0
        assert.equals(0, animation.word(object, "layout").duration)
        assert.is_nil(animation.word({}, "layout"))
    end)
    it("uses the alias default only for layout below theme keys", function()
        local alias = require("somewm.layout_animation")
        assert.equals(0.15, animation.layout_duration)
        assert.equals(0.15, settled({}, "layout").duration)
        alias.duration = 0.6
        assert.equals(0.6, animation.layout_duration)
        alias.enabled = false
        assert.is_false(animation.enabled)
        alias.enabled = true
        assert.equals(0.6, settled({}, "layout").duration)
        assert.equals(0, settled({}, "maximize").duration)
        theme.animation_duration = 0.2
        assert.equals(0.2, settled({}, "layout").duration)
        theme.animation_layout_duration = 0.4
        assert.equals(0.4, settled({}, "layout").duration)
        theme.animation_duration, theme.animation_layout_duration = nil, nil
        alias.duration = 0
        assert.is_nil(animation.word({}, "layout"))
    end)
    it("uses the larger duration for simultaneous focus and box changes", function()
        theme.animation_focus_duration = 1
        theme.animation_layout_duration = 0.4
        local object = {}
        assert.same({properties = {"box", "border_color"}, duration = 0},
            animation.word(object, {"layout", "focus"}))
        assert.equals(1, animation.word(object, {"layout", "focus"}).duration)
        theme.animation_layout_duration = 2
        assert.equals(2, animation.word(object, {"layout", "focus"}).duration)
        object.animation = false
        assert.equals(0, animation.word(object, {"layout", "focus"}).duration)
    end)
    it("returns policy durations without marking the first declaration seen", function()
        local object = {animation = {focus = 1}}
        assert.equals(1, animation.duration(object, "focus"))
        assert.equals(0, animation.duration(object, "layout"))
        assert.equals(0, animation.word(object, "focus").duration)
        theme.animation_focus_duration = 2
        assert.equals(1, animation.duration(object, "focus"))
        object.animation = nil
        assert.equals(2, animation.duration(object, "focus"))
        theme.animation_focus_duration = nil
        theme.animation_duration = 0.4
        assert.equals(0.4, animation.duration(object, "focus"))
        object.animation = false
        assert.equals(0, animation.duration(object, "focus"))
    end)
    it("declares the border word whenever the object has a focus duration", function()
        local object = {animation = {focus = 1}}
        assert.same({properties = {"box", "border_color"}, duration = 0},
            animation.word(object, "layout"))
        assert.same({"box", "border_color"}, animation.word(object, "layout").properties)
        object.animation.focus = 0
        assert.equals("box", animation.word(object, "layout").properties)
    end)
    it("selects authored entrance and departure styles by trigger", function()
        theme.animation_appear, theme.animation_appear_duration = "slide_left", 1
        theme.animation_disappear, theme.animation_disappear_duration = "slide_right", 2
        theme.animation_tag_duration = 0.5
        local object = {animation = {appear = "grow", tag = "slide_up"}}
        local word = animation.word(object, "appear")
        assert.equals("grow", word.enter)
        assert.equals(1, word.duration)
        assert.equals("slide_right", word.exit)
        assert.equals(2, word.exit_duration)
        assert.equals("slide_up", word.tag_exit)
        assert.equals(0.5, word.tag_duration)
        assert.equals("slide_up", animation.word(object, "tag").enter)
        assert.is_nil(animation.word(object, "layout").enter)
        object.animation = false
        assert.is_nil(animation.word(object, "appear").enter)
    end)
    it("accepts effect lists from client policies and theme fallbacks", function()
        theme.animation_duration = 1
        theme.animation_appear = {"fade", "slide_left"}
        theme.animation_disappear = {"grow", "fade"}
        theme.animation_tag = {"fade", "slide_up"}
        local object = {animation = {appear = {"grow", "fade", "slide_right"}}}
        local word = animation.word(object, "appear")
        assert.same({"grow", "fade", "slide_right"}, word.enter)
        assert.same({"grow", "fade"}, word.exit)
        assert.same({"fade", "slide_up"}, word.tag_exit)
        assert.equals(1, word.duration)
        object.animation = nil
        assert.same({"fade", "slide_left"}, animation.word(object, "appear").enter)
        object.animation = {appear = false, tag = false}
        assert.is_nil(animation.word(object, "appear").enter)
        assert.is_nil(animation.word(object, "tag").tag_exit)
    end)
    it("keeps list occurrences stable across copied policy reads", function()
        theme.animation_duration = 1
        local object = {animation = {appear = {"grow", "fade"}}}
        local first = animation.word(object, "appear").enter
        object.animation = {appear = {"grow", "fade"}}
        assert.equals(first, animation.word(object, "appear").enter)
        object.animation.appear[1] = "slide_left"
        assert.same({"grow", "fade"}, first)
        assert.same({"slide_left", "fade"}, animation.word(object, "appear").enter)
    end)
    it("recognizes grow in either order and respects a leading none", function()
        for _, value in ipairs {"grow", "collapse", {"fade", "grow"}, {"collapse", "fade"}, {"grow", "none"}} do
            assert.is_true(animation.has_effect(value, "grow"))
        end
        for _, value in ipairs {"fade", {"none", "grow"}, {"fade", "slide_left"}} do
            assert.is_false(animation.has_effect(value, "grow"))
        end
        assert.is_false(animation.has_effect(nil, "grow"))
    end)
    -- The frame snaps a word while motion is off and still emits its signals.
    it("keeps a composed client policy while motion is off", function()
        theme.animation_duration = 2
        theme.animation_appear_duration = 1
        local object = {animation = {appear = {"fade", "grow"}, disappear = {"fade", "slide_left"}}}
        local moving = animation.word(object, "appear")
        assert.equals(1, moving.duration)
        animation.enabled = false
        assert.same(moving, animation.word(object, "appear"))
        animation.enabled = true
        animation.reduced_motion = true
        assert.same(moving, animation.word(object, "appear"))
        animation.reduced_motion = nil
        assert.equals(2, moving.exit_duration)
        object.animation = false
        local word = animation.word(object, "appear")
        assert.is_nil(word.enter)
        assert.equals(0, word.duration)
    end)
    it("snaps configured objects without a matching duration", function()
        theme.animation_maximize_duration = 0.4
        assert.equals(0, settled({}, "floating").duration)
    end)
    it("retains a snap record when configuration disappears", function()
        local object = {animation = {layout = 0.3}}
        settled(object, "layout")
        object.animation = nil
        assert.same({properties = "box", duration = 0}, animation.word(object, "layout"))
    end)
    it("keeps the layout duration while motion is off", function()
        local object = {animation = {layout = 0.3}}
        settled(object, "layout")
        animation.enabled = false
        assert.equals(0.3, animation.word(object, "layout").duration)
        animation.enabled = true
        animation.reduced_motion = true
        assert.equals(0.3, animation.word(object, "layout").duration)
    end)
    it("requests a frame when the global switch changes", function()
        local old = _G.awesome
        local frames = 0
        _G.awesome = {_clay_dirty = function() frames = frames + 1 end}
        animation.enabled = false
        animation.enabled = false
        animation.enabled = true
        _G.awesome = old
        assert.equals(2, frames)
        assert.is_true(animation.enabled)
    end)
    it("selects one-shot durations ahead of widget fields and suppresses descendants", function()
        local object, item = {}, {}
        local policy = {item = item, field = {bg = 1}}
        local mapping = {bg = "background"}
        assert.equals(0, animation.widget_word(object, mapping, policy).duration)
        assert.equals(1, animation.widget_word(object, mapping, policy).duration)
        policy.once = {bg = .4}
        assert.equals(.4, animation.widget_word(object, mapping, policy).duration)
        policy.off = true
        assert.equals(0, animation.widget_word(object, mapping, policy).duration)
        policy.off, policy.once, policy.field = false, nil, nil
        object.bg = "changed"
        assert.equals(0, animation.widget_word(object, mapping, policy).duration)
    end)
    it("allows a one-shot after an unconfigured declaration and then snaps", function()
        local object, policy = {}, {item = {}}
        local mapping = {forced_width = "width"}
        assert.is_nil(animation.widget_word(object, mapping, policy))
        policy.once = {forced_width = .5}
        assert.equals(.5, animation.widget_word(object, mapping, policy).duration)
        policy.once = nil
        assert.equals(.5, animation.widget_word(object, mapping, policy).duration)
        object.forced_width = 20
        assert.equals(0, animation.widget_word(object, mapping, policy).duration)
        policy.field = {forced_width = 1}
        animation.enabled = false
        assert.equals(1, animation.widget_word(object, mapping, policy).duration)
    end)

    it("reads widget theme durations below the object and one-shot levels", function()
        local object, policy = {bg = "color"}, {item = {}}
        local mapping = {bg = "background"}
        theme.animation_duration = .6
        assert.is_nil(animation.widget_word(object, mapping, policy))
        policy.field = {bg = false}
        assert.is_nil(animation.widget_word(object, mapping, policy))
        policy.field = {bg = true}
        assert.equals(.6, animation.widget_word(object, mapping, policy).duration)
        theme.animation_bg_duration = .5
        assert.equals(.5, animation.widget_word(object, mapping, policy).duration)
        policy.field = {bg = .4}
        assert.equals(.4, animation.widget_word(object, mapping, policy).duration)
        policy.once = {bg = .3}
        assert.equals(.3, animation.widget_word(object, mapping, policy).duration)
        policy.off = true
        assert.equals(0, animation.widget_word(object, mapping, policy).duration)
    end)

    it("omits enter and exit effects when their trigger duration is zero", function()
        theme.animation_layout_duration = 0.2
        local object = {}
        local tag_word = animation.word(object, "tag")
        assert.equals(0, tag_word.duration)
        assert.is_nil(tag_word.enter)
        assert.is_nil(tag_word.tag_exit)

        theme.animation_focus_duration = 0.1
        local combo = animation.word(object, {"tag", "focus"})
        assert.is_nil(combo.enter)

        theme.animation_appear = "grow"
        theme.animation_disappear = "fade"
        local appear_word = animation.word({}, "appear")
        assert.equals(0, appear_word.duration)
        assert.is_nil(appear_word.enter)
        assert.is_nil(appear_word.exit)
    end)

    it("propagates easing, delay, and stagger through client and widget words", function()
        theme.animation_easing = "ease_in_out"
        theme.animation_delay = 0.05
        local c = {animation = {duration = 0.3, easing = {0.25, 0.1, 0.25, 1.0}, delay = 0.1}}
        settled(c, "layout")
        local cw = animation.word(c, "layout")
        assert.equals(0.3, cw.duration)
        assert.same({0.25, 0.1, 0.25, 1.0}, cw.easing)
        assert.equals(0.1, cw.delay)

        local custom_fn = function(t) return t * t end
        local w = {bg = "#111111"}
        local policy = {item = {}, field = {duration = 0.25, properties = {"bg", "position"}, easing = custom_fn, delay = 0.02}, stagger_delay = 0.06}
        local mapping = {bg = "background", position = "position"}
        animation.widget_word(w, mapping, policy)
        local ww = animation.widget_word(w, mapping, policy)
        assert.equals(0.25, ww.duration)
        assert.equals(custom_fn, ww.easing)
        assert.is_true(math.abs(ww.delay - 0.08) < 1e-6)
    end)

    it("supports unified theme defaults for panels and widgets", function()
        theme.animation_panel_duration = 0.25
        theme.animation_panel_enter = "slide_left"
        theme.animation_panel_exit = "fade"
        theme.animation_panel_easing = "linear"
        theme.animation_panel_delay = 0.04
        local pw = animation.panel_word({})
        assert.equals(0.25, pw.duration)
        assert.equals("slide_left", pw.enter)
        assert.equals("fade", pw.exit)
        assert.equals("linear", pw.easing)
        assert.equals(0.04, pw.delay)

        theme.animation_widget_duration = 0.35
        theme.animation_widget_easing = "ease_in"
        theme.animation_widget_delay = 0.03
        local w = {bg = "#222222"}
        local policy = {item = {}, field = {bg = true}}
        local mapping = {bg = "background"}
        animation.widget_word(w, mapping, policy)
        local ww = animation.widget_word(w, mapping, policy)
        assert.equals(0.35, ww.duration)
        assert.equals("ease_in", ww.easing)
        assert.equals(0.03, ww.delay)
    end)

    it("respects reduced_motion and emits property signals", function()
        local old = _G.awesome
        local frames = 0
        _G.awesome = {_clay_dirty = function() frames = frames + 1 end}
        local enabled_events, rm_events = {}, {}
        animation:connect_signal("property::enabled", function(_, v)
            enabled_events[#enabled_events + 1] = v
        end)
        animation:connect_signal("property::reduced_motion", function(_, v)
            rm_events[#rm_events + 1] = v
        end)
        theme.animation_layout_duration = 0.3
        local c = {}
        settled(c, "layout")
        assert.equals(0.3, animation.word(c, "layout").duration)
        animation.enabled = false
        animation.enabled = false
        animation.enabled = true
        assert.same({false, true}, enabled_events)
        animation.reduced_motion = true
        assert.is_true(animation.reduced_motion)
        -- The word keeps its duration. The frame snaps it.
        assert.equals(0.3, animation.word(c, "layout").duration)
        assert.is_true(frames >= 3)
        animation.reduced_motion = false
        assert.is_false(animation.reduced_motion)
        assert.equals(0.3, animation.word(c, "layout").duration)
        assert.same({true, false}, rm_events)
        animation.reduced_motion = nil
        _G.awesome = old
    end)

    it("ignores a theme value the frame cannot read and warns once for the key", function()
        local debug = require("gears.debug")
        local saved, warnings = debug.print_warning, {}
        debug.print_warning = function(text) warnings[#warnings + 1] = text end
        theme.animation_duration = 0.4
        theme.animation_easing = "bouncy"
        theme.animation_appear = "wobble"
        local object = {}
        local word = settled(object, "layout")
        local appear = animation.word(object, "appear")
        debug.print_warning = saved
        assert.equals(0.4, word.duration)
        assert.is_nil(word.easing)
        assert.is_nil(appear.enter)
        table.sort(warnings)
        assert.same({
            "somewm.animation: beautiful.animation_appear is not valid and is ignored",
            "somewm.animation: beautiful.animation_easing is not valid and is ignored",
        }, warnings)
    end)

    it("holds no property after a policy of only enter or exit is removed", function()
        local object, policy = {}, {item = {}, field = {duration = 1, enter = "fade"}}
        local mapping = {forced_width = "width"}
        assert.equals("fade", animation.widget_word(object, mapping, policy).enter)
        policy.field = nil
        assert.same({duration = 1, properties = false}, animation.widget_word(object, mapping, policy))
    end)

    it("uses unified client enter/exit on tag switches unless tag overrides it", function()
        local c = {animation = {duration = 0.4, enter = "fade", exit = "slide_left"}}
        local tw = animation.word(c, "tag")
        assert.equals("fade", tw.enter)
        assert.equals("slide_left", tw.tag_exit)
        assert.equals(0.4, tw.duration)
        assert.equals(0.4, tw.tag_duration)

        local c2 = {animation = {duration = 0.4, enter = "fade", exit = "slide_left", tag = "scale"}}
        local tw2 = animation.word(c2, "tag")
        assert.equals("scale", tw2.enter)
        assert.equals("scale", tw2.tag_exit)
    end)

    it("supports widget enter/exit and defaults unified duration to box", function()
        local w = {}
        local p1 = {item = {}, field = {duration = 0.5, enter = "fade", exit = "fade"}}
        local w1 = animation.widget_word(w, {box = "box", bg = "background"}, p1)
        assert.equals(0.5, w1.duration)
        assert.equals("fade", w1.enter)
        assert.equals("fade", w1.exit)
        assert.equals(0.5, w1.exit_duration)
        assert.equals("above", w1.exit_order)
        local ordered = {item = {}, field = {duration = 0.5, exit = "fade", exit_order = "underneath"}}
        assert.equals("underneath", animation.widget_word({}, {box = "box"}, ordered).exit_order)
        local entering = {item = {}, field = {duration = 0.5, enter = "fade"}}
        assert.is_nil(animation.widget_word({}, {box = "box"}, entering).exit_order)

        local w2_obj = {}
        local p2 = {item = {}, field = {duration = 0.3}}
        local first = animation.widget_word(w2_obj, {box = "box", bg = "background"}, p2)
        assert.equals(0, first.duration)
        local second = animation.widget_word(w2_obj, {box = "box", bg = "background"}, p2)
        assert.equals(0.3, second.duration)
        assert.same({"box"}, second.properties)
    end)

    it("translates geometry and bg to frame words without mutating the policy", function()
        local c1 = {animation = {duration = 0.2, properties = {"geometry", "border_color"}}}
        assert.same({"box", "border_color"}, settled(c1, "layout").properties)
        assert.same({"geometry", "border_color"}, c1.animation.properties)

        local c2 = {animation = {duration = 0.2, properties = "geometry"}}
        assert.equals("box", settled(c2, "layout").properties)
        assert.equals("geometry", c2.animation.properties)

        local c3 = {animation = {duration = 0.2, properties = "bg"}}
        assert.equals("background", settled(c3, "layout").properties)
        assert.equals("bg", c3.animation.properties)

        local bar1 = {animation = {duration = 0.2, properties = "bg"}}
        assert.equals("background", animation.panel_word(bar1).properties)
        assert.equals("bg", bar1.animation.properties)

        local bar2 = {animation = {duration = 0.2, properties = {"geometry", "bg"}}}
        assert.same({"box", "background"}, animation.panel_word(bar2).properties)
        assert.same({"geometry", "bg"}, bar2.animation.properties)

        theme.animation_panel_duration = 0.2
        theme.animation_panel_properties = {"geometry", "bg"}
        assert.same({"box", "background"}, animation.panel_word({}).properties)
        theme.animation_panel_duration, theme.animation_panel_properties = nil, nil

        local w = {}
        local mapping = {box = "box", bg = "background"}
        local p = {item = {}, field = {duration = 0.2, properties = "geometry"}}
        animation.widget_word(w, mapping, p)
        local ww = animation.widget_word(w, mapping, p)
        assert.same({"box"}, ww.properties)
        assert.equals(0.2, ww.duration)
        assert.equals("geometry", p.field.properties)
    end)

    it("picks the first property in sort order when durations tie", function()
        local mapping = {
            alpha = "opacity", bg = "background", border_color = "border_color",
            fg = "fg", height = "height", width = "width", x = "x", y = "y",
        }
        local field = {
            alpha = {duration = 0.5, easing = "linear", delay = 0.01},
            bg = {duration = 0.5, easing = "ease_in", delay = 0.02},
            border_color = {duration = 0.5, easing = "ease_in_out", delay = 0.03},
            fg = {duration = 0.5, easing = "ease_in", delay = 0.04},
            height = {duration = 0.5, easing = "ease_in_out", delay = 0.05},
            width = {duration = 0.5, easing = "ease_in", delay = 0.06},
            x = {duration = 0.5, easing = "ease_in_out", delay = 0.07},
            y = {duration = 0.5, easing = "ease_in", delay = 0.08},
        }
        local w = {}
        local p = {item = {}, field = field}
        animation.widget_word(w, mapping, p)
        local ww = animation.widget_word(w, mapping, p)
        assert.equals(0.5, ww.duration)
        assert.equals("linear", ww.easing)
        assert.equals(0.01, ww.delay)

        -- A strictly longer duration on a later-sorted property still wins.
        field.y = {duration = 0.8, easing = "ease_in_out", delay = 0.09}
        local ww2 = animation.widget_word(w, mapping, p)
        assert.equals(0.8, ww2.duration)
        assert.equals("ease_in_out", ww2.easing)
        assert.equals(0.09, ww2.delay)
    end)

    it("merges visible over flat settings in panel_word", function()
        local bar = {animation = {
            duration = 0.3,
            easing = "linear",
            delay = 0.05,
            enter = "grow",
            properties = "bg",
            visible = {enter = "fade", exit = "fade"},
        }}
        local pw = animation.panel_word(bar)
        assert.equals(0.3, pw.duration)
        assert.equals("linear", pw.easing)
        assert.equals(0.05, pw.delay)
        assert.equals("fade", pw.enter)
        assert.equals("fade", pw.exit)
        assert.equals("background", pw.properties)
        assert.equals("grow", bar.animation.enter)

        local bar2 = {animation = {duration = 0.3, visible = {duration = 0.6, enter = "fade"}}}
        assert.equals(0.6, animation.panel_word(bar2).duration)
    end)

    it("tracks forced_width under properties = width so removing the policy snaps changes", function()
        local mapping = {forced_width = "width", width = "width",
            forced_height = "height", height = "height"}
        local w = {forced_width = 100}
        local p = {item = {}, field = {duration = 0.2, properties = "width"}}
        animation.widget_word(w, mapping, p)
        assert.equals(0.2, animation.widget_word(w, mapping, p).duration)
        p.field = nil
        w.forced_width = 300
        assert.equals(0, animation.widget_word(w, mapping, p).duration)
    end)

    it("snaps a client trigger set to false without falling back to duration", function()
        local c_focus = {animation = {duration = 0.5, focus = false}}
        local focus_word = settled(c_focus, "layout")
        assert.equals("box", focus_word.properties)
        assert.equals(0.5, focus_word.duration)

        local c_layout = {animation = {duration = 0.5, layout = false}}
        assert.equals(0, settled(c_layout, "layout").duration)
    end)

    it("keeps properties = false on a wibox ahead of theme animation_panel_properties", function()
        theme.animation_panel_properties = "size"
        local bar = {animation = {duration = 0.2, properties = false}}
        assert.equals(false, animation.panel_word(bar).properties)
    end)

    it("passes effect value tables through word builders, theme keys and entrance cache", function()
        -- Client appear/disappear/tag effect value tables
        local c = {animation = {appear = {opacity = 0, scale = 0.9}, duration = 0.2}}
        local cw = animation.word(c, "appear")
        assert.equals(0.2, cw.duration)
        assert.same({opacity = 0, scale = 0.9}, cw.enter)

        local c2 = {animation = {disappear = {"fade", opacity = 0.5}, tag = {offset = {y = 12}}, duration = 0.3}}
        local cw2 = animation.word(c2, "tag")
        assert.same({offset = {y = 12}}, cw2.enter)
        assert.same({offset = {y = 12}}, cw2.tag_exit)
        assert.same({"fade", opacity = 0.5}, cw2.exit)

        -- Deep caching for nested offset tables across copied policy reads
        local c3 = {animation = {appear = {opacity = 0, offset = {y = 6}}, duration = 0.2}}
        local first = animation.word(c3, "appear").enter
        c3.animation = {appear = {opacity = 0, offset = {y = 6}}, duration = 0.2}
        assert.equals(first, animation.word(c3, "appear").enter)
        c3.animation.appear.offset.y = 20
        assert.same({opacity = 0, offset = {y = 6}}, first)
        assert.same({opacity = 0, offset = {y = 20}}, animation.word(c3, "appear").enter)

        -- Panel and theme keys
        theme.animation_panel_duration = 0.2
        theme.animation_panel_enter = {opacity = 0, scale = 0.95}
        theme.animation_panel_exit = {opacity = 0}
        local pw = animation.panel_word({})
        assert.equals(0.2, pw.duration)
        assert.same({opacity = 0, scale = 0.95}, pw.enter)
        assert.same({opacity = 0}, pw.exit)

        theme.animation_appear = {opacity = 0, scale = 0.9}
        theme.animation_disappear = {offset = {y = 10}}
        theme.animation_tag = {"slide_left", opacity = 0}
        theme.animation_duration = 0.25
        local tw = animation.word({}, "appear")
        assert.same({opacity = 0, scale = 0.9}, tw.enter)
        assert.same({offset = {y = 10}}, tw.exit)
        assert.same({"slide_left", opacity = 0}, tw.tag_exit)

        -- Widget word builder
        local w = {}
        local ww = animation.widget_word(w, {box = "box"}, {
            item = {}, field = {duration = 0.15, enter = {opacity = 0, offset = {y = 6}}},
        })
        assert.equals(0.15, ww.duration)
        assert.same({opacity = 0, offset = {y = 6}}, ww.enter)

        -- has_effect with value tables
        assert.is_true(animation.has_effect({"grow", opacity = 0}, "grow"))
        assert.is_false(animation.has_effect({opacity = 0, scale = 0.9}, "grow"))
        assert.is_false(animation.has_effect({"none", opacity = 0}, "grow"))
    end)

end)
