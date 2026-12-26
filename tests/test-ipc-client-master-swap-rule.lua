---------------------------------------------------------------------------
--- Test: `client master`, `client swap`, `client zoom`, and `rule add`.
--
-- Covers removed awful.client helper calls and JSON rule parsing.
---------------------------------------------------------------------------

local runner = require("_runner")
local async = require("_async")
local test_client = require("_client")
local awful_client = require("awful.client")
local awful_screen = require("awful.screen")
local ipc = require("awful.ipc")

if not test_client.is_available() then
    return runner.skip("no terminal available for test clients")
end

local function expect_ok(cmd)
    local res = ipc.dispatch(cmd)
    assert(res and res:match("^OK\n"), cmd .. " failed: " .. tostring(res))
    return res
end

local function expect_error(cmd)
    local res = ipc.dispatch(cmd)
    assert(res and res:match("^ERROR "), cmd .. " unexpectedly succeeded: " .. tostring(res))
    return res
end

runner.run_async(function()
    test_client("ipc_c1")
    local c1 = async.wait_for_client("ipc_c1", 5)
    assert(c1, "c1 did not appear")

    test_client("ipc_c2")
    local c2 = async.wait_for_client("ipc_c2", 5)
    assert(c2, "c2 did not appear")

    local s = awful_screen.focused()
    assert(s, "No focused screen")

    -- client master
    local before = awful_client.visible(s)
    assert(#before >= 2, "Expected at least 2 visible clients")
    local master_res = expect_ok("client master")
    assert(master_res:find("id=" .. before[1].id, 1, true),
        "client master should report first visible client: " .. master_res)

    -- client swap
    expect_ok("client swap " .. c1.id .. " " .. c2.id)
    local after_swap = awful_client.visible(s)
    local function index_of(tbl, target)
        for i, c in ipairs(tbl) do
            if c == target then return i end
        end
        return nil
    end
    assert(index_of(before, c1) == index_of(after_swap, c2)
        and index_of(before, c2) == index_of(after_swap, c1),
        "client swap did not exchange client positions")

    -- client zoom
    expect_ok("client zoom " .. c2.id)
    local after_zoom = awful_client.visible(s)
    assert(after_zoom[1] == c2, "client zoom did not move c2 to master")

    -- rule add / test / remove (including colons and brackets in strings)
    local add1 = expect_ok(
        'rule add {"id":"ipc_test_rule","rule":{"class":"ipc_c1"},"properties":{"floating":true,"opacity":0.8}}'
    )
    assert(add1:find("Added rule: ipc_test_rule", 1, true), "unexpected rule add reply: " .. add1)

    local add2 = expect_ok(
        'rule add {"id":"ipc_test_rule2","rule":{"name":"a: [b]"},"properties":{"floating":false}}'
    )
    assert(add2:find("Added rule: ipc_test_rule2", 1, true), "unexpected rule add reply: " .. add2)

    local test_res = expect_ok("rule test " .. c1.id)
    assert(test_res:find("ipc_test_rule", 1, true), "rule test should match ipc_test_rule: " .. test_res)

    expect_ok("rule remove ipc_test_rule")
    expect_ok("rule remove ipc_test_rule2")

    expect_error("rule add {bad}")
    expect_error("rule add 123")

    c1:kill()
    c2:kill()
    runner.done()
end)
