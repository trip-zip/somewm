describe("naughty.dbus lifecycle", function()
    local saved_loaded = {}
    local saved_globals = {}

    local signals
    local own_calls
    local unown_calls
    local proxy_calls
    local unregister_calls
    local next_owner_id

    local function new_cancellable()
        local cancelled = false
        return {
            cancel = function() cancelled = true end,
            is_cancelled = function() return cancelled end,
        }
    end

    local function make_fake_conn()
        local reg_id = 100
        return {
            register_object = function()
                reg_id = reg_id + 1
                return reg_id
            end,
            unregister_object = function(_self, id)
                unregister_calls[#unregister_calls + 1] = id
            end,
        }
    end

    local function load_dbus(opts)
        opts = opts or {}
        signals = {}
        own_calls = {}
        unown_calls = {}
        proxy_calls = {}
        unregister_calls = {}
        next_owner_id = 0

        package.loaded["lgi"] = {
            cairo = {},
            GLib = {},
            Gio = {
                BusType = { SESSION = 1 },
                BusNameOwnerFlags = { NONE = 0, DO_NOT_QUEUE = 4 },
                DBusProxyFlags = { DO_NOT_LOAD_PROPERTIES = 4 },
                DBusArgInfo = function(t) return t end,
                DBusMethodInfo = function(t) return t end,
                DBusSignalInfo = function(t) return t end,
                DBusInterfaceInfo = function(t) return t end,
                Cancellable = new_cancellable,
                DBusProxy = {
                    new_for_bus = function(_bus_type, _flags, _info, name, path, iface, cancellable, cb)
                        proxy_calls[#proxy_calls + 1] = {
                            name = name,
                            path = path,
                            iface = iface,
                            cancellable = cancellable,
                            cb = cb,
                        }
                    end,
                },
                bus_own_name = function(bus_type, name, flags, on_acquire, on_acquired, on_lost)
                    next_owner_id = next_owner_id + 1
                    local entry = {
                        id = next_owner_id,
                        bus_type = bus_type,
                        name = name,
                        flags = flags,
                        on_acquire = on_acquire,
                        on_acquired = on_acquired,
                        on_lost = on_lost,
                    }
                    own_calls[#own_calls + 1] = entry
                    return entry.id
                end,
                bus_unown_name = function(id)
                    unown_calls[#unown_calls + 1] = id
                end,
            },
            GObject = {
                Closure = function(fn) return fn end,
            },
        }

        package.loaded["gears.surface"] = {}
        package.loaded["gears.debug"] = {}
        package.loaded["naughty.core"] = { connect_signal = function() end }
        package.loaded["naughty.constants"] = { config = { mapping = {}, defaults = {} } }
        package.loaded["naughty.notification"] = {}
        package.loaded["naughty.action"] = {}

        _G.awesome = {
            version = "v9999",
            startup = opts.startup == true,
            connect_signal = function(name, fn)
                signals[name] = signals[name] or {}
                signals[name][#signals[name] + 1] = fn
            end,
        }

        package.loaded["naughty.dbus"] = nil
        return require("naughty.dbus")
    end

    local function emit_signal(name)
        for _, fn in ipairs(signals[name] or {}) do
            fn()
        end
    end

    local modules_to_save = {
        "lgi",
        "gears.surface",
        "gears.debug",
        "naughty.core",
        "naughty.constants",
        "naughty.notification",
        "naughty.action",
        "naughty.dbus",
    }

    setup(function()
        for _, name in ipairs(modules_to_save) do
            saved_loaded[name] = package.loaded[name]
        end
        saved_globals.awesome = _G.awesome
    end)

    teardown(function()
        for _, name in ipairs(modules_to_save) do
            package.loaded[name] = saved_loaded[name]
        end
        _G.awesome = saved_globals.awesome
    end)

    it("defers bus ownership until startup and uses DO_NOT_QUEUE", function()
        local ndbus = load_dbus({ startup = true })

        assert.is_true(ndbus.enabled)
        assert.is_false(ndbus.owned)
        assert.are.equal(0, #own_calls)
        assert.are.equal(0, #proxy_calls)

        emit_signal("startup")

        assert.are.equal(1, #own_calls)
        assert.are.equal(1, #proxy_calls)
        assert.are.equal("org.freedesktop.Notifications", own_calls[1].name)
        assert.are.equal(4, own_calls[1].flags)

        local conn = make_fake_conn()
        own_calls[1].on_acquire(conn, "org.freedesktop.Notifications")
        own_calls[1].on_acquired(conn, "org.freedesktop.Notifications")
        assert.is_true(ndbus.owned)

        own_calls[1].on_lost(conn, "org.freedesktop.Notifications")
        assert.is_false(ndbus.owned)
    end)

    it("never touches the bus when disabled during rc.lua before startup", function()
        local ndbus = load_dbus({ startup = true })
        ndbus.enabled = false
        assert.is_false(ndbus.enabled)

        emit_signal("startup")

        assert.are.equal(0, #own_calls)
        assert.are.equal(0, #proxy_calls)
        assert.is_false(ndbus.owned)
    end)

    it("supports toggling back on before startup without acquiring early", function()
        local ndbus = load_dbus({ startup = true })
        ndbus.enabled = false
        ndbus.enabled = true
        assert.are.equal(0, #own_calls)

        emit_signal("startup")
        assert.are.equal(1, #own_calls)
    end)

    it("acquires immediately when required after startup", function()
        local ndbus = load_dbus({ startup = false })

        assert.is_true(ndbus.enabled)
        assert.are.equal(1, #own_calls)
        assert.are.equal(1, #proxy_calls)
    end)

    it("releases and re-acquires cleanly when toggled at runtime", function()
        local ndbus = load_dbus({ startup = false })
        local first_own = own_calls[1]
        local first_proxy = proxy_calls[1]
        local conn = make_fake_conn()

        first_own.on_acquire(conn, "org.freedesktop.Notifications")
        first_own.on_acquired(conn, "org.freedesktop.Notifications")
        assert.is_true(ndbus.owned)

        ndbus.enabled = false
        assert.is_false(ndbus.enabled)
        assert.is_false(ndbus.owned)
        assert.are.same({ first_own.id }, unown_calls)
        assert.are.equal(1, #unregister_calls)
        assert.is_true(first_proxy.cancellable.is_cancelled())

        -- Stale callbacks from the previous generation must be ignored.
        first_own.on_acquired(conn, "org.freedesktop.Notifications")
        assert.is_false(ndbus.owned)

        -- Re-enabling starts a fresh owner and proxy.
        ndbus.enabled = true
        assert.is_true(ndbus.enabled)
        assert.are.equal(2, #own_calls)
        assert.are.equal(2, #proxy_calls)

        own_calls[2].on_acquire(conn, "org.freedesktop.Notifications")
        own_calls[2].on_acquired(conn, "org.freedesktop.Notifications")
        assert.is_true(ndbus.owned)
    end)

    it("validates enabled type and rejects writes to owned", function()
        local ndbus = load_dbus({ startup = true })

        assert.has_error(function()
            ndbus.enabled = "yes"
        end)
        assert.has_error(function()
            ndbus.owned = true
        end)
    end)

    it("re-attempts acquisition on enabled = true after name was lost", function()
        local ndbus = load_dbus({ startup = false })
        local conn = make_fake_conn()

        own_calls[1].on_lost(conn, "org.freedesktop.Notifications")
        assert.is_false(ndbus.owned)

        ndbus.enabled = true
        assert.are.same({ own_calls[1].id }, unown_calls)
        assert.are.equal(2, #own_calls)

        own_calls[2].on_acquire(conn, "org.freedesktop.Notifications")
        own_calls[2].on_acquired(conn, "org.freedesktop.Notifications")
        assert.is_true(ndbus.owned)
    end)

    it("cancels pending startup if exit fires first", function()
        local ndbus = load_dbus({ startup = true })

        emit_signal("exit")
        emit_signal("startup")

        assert.are.equal(0, #own_calls)
        assert.is_false(ndbus.owned)
    end)
end)
