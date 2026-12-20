---------------------------------------------------------------------------
-- A focused client moved with c:move_to_screen() to a screen that already
-- shows another client keeps the focus and is not marked urgent.
---------------------------------------------------------------------------

local awful = require("awful")
local runner = require("_runner")

local physical = screen.primary
local g = physical.geometry
local half = math.floor(g.width / 2)
local fake, moved, other

local function find_client_binary()
    local somewm = os.getenv("SOMEWM") or "./build-test/somewm"
    local build_dir = somewm:match("^(.*)/somewm$") or "./build-test"
    for _, candidate in ipairs({
        build_dir .. "/test-fullscreen-client",
        "./build/test-fullscreen-client",
        "./build-test/test-fullscreen-client",
    }) do
        local file = io.open(candidate, "r")
        if file then
            file:close()
            return candidate
        end
    end
end

local client_binary = find_client_binary()
if not client_binary then
    return runner.skip("test-fullscreen-client is not built")
end

local function shown_on(c, s)
    return c.screen == s and c.first_tag and c.first_tag.screen == s and c:isvisible()
end

runner.run_steps({
    function()
        physical:fake_resize(g.x, g.y, half, g.height)
        fake = screen.fake_add(g.x + half, g.y, g.width - half, g.height)
        if #fake.tags == 0 then
            awful.tag({ "1" }, fake, awful.layout.suit.floating)
        end
        for s in screen do
            s.selected_tag.layout = awful.layout.suit.floating
        end
        return true
    end,

    function(count)
        if count == 1 then awful.spawn(client_binary) end
        other = client.get()[1]
        if not other then return nil end
        other.screen = fake
        return true
    end,

    function()
        if not shown_on(other, fake) then return nil end
        return true
    end,

    function(count)
        if count == 1 then awful.spawn(client_binary) end
        for _, c in ipairs(client.get()) do
            if c ~= other then moved = c end
        end
        if not moved then return nil end
        if moved.screen ~= physical then
            moved.screen = physical
            return nil
        end
        if not shown_on(moved, physical) then return nil end
        if client.focus ~= moved then
            client.focus = moved
            return nil
        end
        if not moved.active then return nil end

        moved:move_to_screen(fake)
        -- The tags follow in a delayed call. Until then the client holds the
        -- tag of the screen it left and must still count as visible.
        assert(moved.screen == fake, "client did not move")
        assert(moved:isvisible(), "client is not visible right after it changed screen")
        return true
    end,

    function(count)
        -- Give a wrong focus change the time to arrive before reading it.
        if not shown_on(moved, fake) or count < 5 then return nil end
        assert(client.focus == moved, "the moved client lost the focus")
        assert(moved.active, "the moved client is not active")
        assert(not moved.urgent, "the moved client was marked urgent")
        assert(not other.active, "the other client on the target screen is active")
        return true
    end,

    function()
        fake:fake_remove()
        physical:fake_resize(g.x, g.y, g.width, g.height)
        return true
    end,
})
