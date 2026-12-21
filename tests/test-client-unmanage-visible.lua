---------------------------------------------------------------------------
--- Test: client:unmanage() on a visible Wayland client (issue #1026)
--
-- client_unmanage() clears c->surface.xdg while the toplevel still points
-- at the client. The frame after it stopped sampling the surface, and
-- window_surface_sweep() read the cleared pointer.
--
-- The compositor has to draw frames after unmanage(), and then handle the
-- surface's destroy, without exiting. A step that runs is the proof.
---------------------------------------------------------------------------

local runner = require("_runner")
local async = require("_async")
local test_client = require("_client")

if not test_client.is_available() then
    return runner.skip("no terminal available for test clients")
end

local unmanage_context

client.connect_signal("request::unmanage", function(c, context)
    if c.class == "unmanage_visible" then
        unmanage_context = context
    end
end)

runner.run_async(function()
    test_client("unmanage_visible")
    local c = async.wait_for_client("unmanage_visible", 5)
    assert(c, "Client did not appear")
    assert(c:isvisible(), "Client should be visible, a hidden one is not sampled")

    local pid = c.pid
    assert(pid, "Client has no pid")

    c:unmanage()

    assert(unmanage_context == "user",
        "expected request::unmanage with context 'user', got "
        .. tostring(unmanage_context))
    assert(not c.valid, "client should be invalid after unmanage()")
    for _, other in ipairs(client.get()) do
        assert(other ~= c, "client is still listed after unmanage()")
    end

    -- Several frames without the client's surface.
    async.sleep(1)

    -- kitty ignores SIGTERM while its child runs. SIGKILL gives a real
    -- surface destroy for a client that is already unmanaged.
    os.execute("kill -9 " .. pid)
    async.sleep(1)

    assert(#client.get() == 0, "expected no clients, got " .. #client.get())

    runner.done()
end)
