-- luacheck: globals client screen
-- A client suspended while minimized, hidden or on a hidden tag is woken
-- when it is shown again, and the configure that wakes it carries its new
-- size. Before, a restored client acked the new size while still suspended,
-- drew nothing, and its old smaller frame stayed on screen.
local runner = require('_runner')
local awful = require('awful')
local utils = require('_utils')
local binary = utils.binary_or_skip('./build-test/test-csd-state-client')
if not binary then return end

local log = os.tmpname()
local tag, other, pid_a, pid_b, a, alone_w, last_w, stable

local function lines()
    local out = {}
    local f = io.open(log)
    if not f then return out end
    for line in f:lines() do
        local w, h, s = line:match('^(%d+) (%d+) (%d)$')
        if w then out[#out + 1] = {w = tonumber(w), h = tonumber(h), s = s == '1'} end
    end
    f:close()
    return out
end

local function last()
    local l = lines()
    return l[#l]
end

local function tail()
    local l, out = lines(), {}
    for i = math.max(1, #l - 5), #l do
        out[#out + 1] = string.format('%d %d %d', l[i].w, l[i].h, l[i].s and 1 or 0)
    end
    return 'log tail:\n' .. table.concat(out, '\n')
end

local function by_pid(pid)
    return utils.find_clients(function(c) return c.pid == pid end)[1]
end

-- Polls until done() is true. It fails with the log tail on the last poll
-- run_steps allows, before the runner's own timeout.
local POLLS = 50
local function poll(count, what, done)
    if done() then return true end
    assert(count < POLLS, what .. '\n' .. tail())
end

local function expect(what, suspended, act)
    return function(count)
        if count == 1 then act() end
        return poll(count, what, function()
            local l = last()
            return l and l.s == suspended
        end)
    end
end

local steps = {
    function(count)
        if count == 1 then
            tag = screen.primary.tags[1]
            tag:view_only()
            tag.layout = awful.layout.suit.tile
            pid_a = awful.spawn {binary, '--suspend-log', log}
        end
        return poll(count, 'A did not settle', function()
            a = a or by_pid(pid_a)
            local l = last()
            if not a or not l or l.s then return false end
            a.animation = false
            if l.w ~= last_w then last_w, stable = l.w, 0 return false end
            stable = stable + 1
            alone_w = l.w
            return stable >= 3
        end)
    end,

    function(count)
        if count == 1 then pid_b = awful.spawn {binary} end
        return poll(count, 'A was not configured narrower beside B', function()
            local b, l = by_pid(pid_b), last()
            if b then b.animation = false end
            return b and l and not l.s and l.w < alone_w
        end)
    end,

    function(count)
        if count == 1 then
            a.minimized = true
            by_pid(pid_b):kill()
        end
        return poll(count, 'minimized A was not suspended after B closed', function()
            local l = last()
            return #client.get() == 1 and l and l.s
        end)
    end,

    function(count)
        if count == 1 then a.minimized = false end
        return poll(count, 'restored A was not woken', function()
            local l, suspended = lines(), 0
            for i, line in ipairs(l) do
                if line.s then suspended = i end
            end
            local woken = l[suspended + 1]
            if not woken then return false end
            assert(woken.w == alone_w, string.format(
                'A woke at width %d, expected %d\n%s', woken.w, alone_w, tail()))
            return true
        end)
    end,

    expect('hidden A was not suspended', true, function() a.hidden = true end),
    expect('shown A was not woken', false, function() a.hidden = false end),
    expect('A on a hidden tag was not suspended', true, function()
        other = awful.tag.add('other', {screen = screen.primary})
        other:view_only()
    end),
    expect('A on the viewed tag was not woken', false, function() tag:view_only() end),

    function(count)
        if count == 1 then a:kill() end
        return poll(count, 'A did not close', function()
            if #client.get() > 0 then return false end
            other:delete()
            os.remove(log)
            return true
        end)
    end,
}

runner.run_steps(steps, {wait_per_step = POLLS / 10, kill_clients = false})
