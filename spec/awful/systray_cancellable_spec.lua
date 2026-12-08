describe("awful.systray async D-Bus cancellation on exit", function()
    local systray
    local saved_loaded = {}
    local saved_globals = {}
    local exit_cb
    local watcher_appeared_cb
    local recorded_calls
    local warnings

    local function new_cancellable()
        local cancelled = false
        return {
            cancel = function() cancelled = true end,
            is_cancelled = function() return cancelled end,
        }
    end

    setup(function()
        for _, name in ipairs({"lgi", "gears.debug", "gears.protected_call", "awful.systray"}) do
            saved_loaded[name] = package.loaded[name]
        end
        for _, name in ipairs({"awesome", "systray_item"}) do
            saved_globals[name] = _G[name]
        end

        warnings = {}
        recorded_calls = {}

        local fake_bus = {
            call = function(_self, bus_name, path, iface, method,
                            _params, _reply_type, _flags, _timeout, cancellable, cb)
                recorded_calls[#recorded_calls + 1] = {
                    bus_name = bus_name,
                    path = path,
                    iface = iface,
                    method = method,
                    cancellable = cancellable,
                    cb = cb,
                }
            end,
            call_finish = function()
                error("Operation was cancelled")
            end,
            signal_subscribe = function() return 1 end,
            signal_unsubscribe = function() end,
        }

        package.loaded["lgi"] = {
            Gio = {
                BusType = { SESSION = 1 },
                DBusCallFlags = { NONE = 0 },
                DBusSignalFlags = { NONE = 0 },
                BusNameWatcherFlags = { NONE = 0 },
                Cancellable = new_cancellable,
                bus_get_sync = function() return fake_bus end,
                bus_watch_name_on_connection = function(_bus, _name, _flags, appeared)
                    watcher_appeared_cb = appeared
                    return 42
                end,
                bus_unwatch_name = function() end,
            },
            GLib = {
                PRIORITY_DEFAULT = 0,
                PRIORITY_LOW = 300,
                idle_add = function() return 99 end,
                source_remove = function() end,
                getenv = function() return "1234" end,
                Variant = function(sig, val) return { sig = sig, val = val } end,
                VariantType = setmetatable({
                    new = function(sig) return { sig = sig } end,
                }, {
                    __call = function(_, sig) return { sig = sig } end,
                }),
            },
            GObject = {
                Closure = function(fn) return fn end,
            },
        }
        package.loaded["gears.debug"] = {
            print_warning = function(msg) warnings[#warnings + 1] = msg end,
        }
        package.loaded["gears.protected_call"] = function(fn, ...)
            return fn(...)
        end
        _G.awesome = {
            connect_signal = function(name, fn)
                if name == "exit" then exit_cb = fn end
            end,
            emit_signal = function() end,
        }
        _G.systray_item = {
            unregister = function() end,
        }

        package.loaded["awful.systray"] = nil
        systray = require("awful.systray")
    end)

    teardown(function()
        for name, mod in pairs(saved_loaded) do
            package.loaded[name] = mod
        end
        for name, val in pairs(saved_globals) do
            _G[name] = val
        end
        if saved_loaded["awful.systray"] == nil then
            package.loaded["awful.systray"] = nil
        end
    end)

    before_each(function()
        warnings = {}
        recorded_calls = {}
        watcher_appeared_cb = nil
    end)

    it("attaches a cancellable to async D-Bus calls and cancels them on exit", function()
        assert.is_function(exit_cb)
        assert.is_true(systray.init())

        -- Trigger RegisterStatusNotifierHost and fetch_menu while initialized
        assert.is_function(watcher_appeared_cb)
        watcher_appeared_cb()

        local menu_cb_called = false
        systray.fetch_menu({ bus_name = ":1.99", menu_path = "/MenuBar" }, function()
            menu_cb_called = true
        end)

        assert.equals(2, #recorded_calls)
        assert.equals("RegisterStatusNotifierHost", recorded_calls[1].method)
        assert.equals("GetLayout", recorded_calls[2].method)

        local c1 = recorded_calls[1].cancellable
        local c2 = recorded_calls[2].cancellable
        assert.is_not_nil(c1)
        assert.equals(c1, c2)
        assert.is_false(c1:is_cancelled())

        -- Hot-reload emits "exit", which cancels in-flight D-Bus calls
        exit_cb()
        assert.is_true(c1:is_cancelled())

        -- Drained canceled replies must not invoke user callbacks or warn
        for _, call in ipairs(recorded_calls) do
            call.cb(
                { call_finish = function() error("Operation was cancelled") end },
                {}
            )
        end
        assert.is_false(menu_cb_called)
        assert.equals(0, #warnings)
    end)
end)
