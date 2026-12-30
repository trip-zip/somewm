-- A freely floating client that draws a new size on its own, as a dialog
-- does when it shows a details pane, gets a frame around that size: its
-- geometry follows the drawn size and no CONFIGURE probe asks it back.
-- A tiled client that does the same keeps its cell as its frame.
-- timeout: 60
-- luacheck: globals screen awesome client mousegrabber
local runner = require('_runner')
local awful = require('awful')
local utils = require('_utils')

local binary = assert(utils.binary_or_skip('./build-test/test-transient-client'))
local vpointer = assert(utils.binary_or_skip('./build-test/test-virtual-pointer-client'))
local class = 'follows_commit'
local sizes = '200x500,200x200,300x600,222x333!'
local c, other, report, history, g0, g1, cell, asked, dragged, cleared, focused
-- Every frame solved since the last signal: whether its dump held a
-- CONFIGURE probe.
local frames = {}

local function show(g)
    return g and string.format('%d,%d %dx%d', g.x, g.y, g.width, g.height) or 'nil'
end

-- The first dump line of a role of this client, and its size.
local function line(dump, role)
    for l in dump:gmatch('[^\n]+') do
        if l:match('^%s*' .. role .. ' ' .. class .. ' ') then
            local x, y, w, h = l:match(' box (%-?%d+),(%-?%d+) (%d+)x(%d+)')
            return l, {x = tonumber(x), y = tonumber(y), width = tonumber(w), height = tonumber(h)}
        end
    end
end

local function surface_is(w, h)
    local _, s = line(awesome._clay_tree(screen[1]), 'SURFACE')
    return s and s.width == w and s.height == h
end

-- Every size the client was configured with, in order.
local function configures()
    local out = {}
    local f = io.open(history)
    if not f then return out end
    for l in f:lines() do out[#out + 1] = l end
    f:close()
    return out
end

local function signal()
    frames = {}
    awful.spawn{'kill', '-USR1', tostring(c.pid)}
end

local function committed()
    local s = c._committed_size
    return s and (s.width .. 'x' .. s.height) or 'nil'
end

local function state()
    local dump = awesome._clay_tree(screen[1])
    return string.format('geometry %s, committed %s, CONFIGURE %s, SURFACE %s, CLIENT %s, configures {%s}',
        show(c:geometry()), committed(), tostring((line(dump, 'CONFIGURE'))),
        tostring((line(dump, 'SURFACE'))), tostring((line(dump, 'CLIENT'))),
        table.concat(configures(), ', '))
end

-- A drawn size the frame follows: the geometry is want, the committed
-- record is gone, the dump has no CONFIGURE probe and SURFACE is w x h.
local function follows(want, w, h)
    local g = c:geometry()
    local dump = awesome._clay_tree(screen[1])
    local ok = surface_is(w, h)
    return ok and g.x == want.x and g.y == want.y and g.width == want.width
        and g.height == want.height and c._committed_size == nil and not line(dump, 'CONFIGURE')
end

local function wait_follows(n, want, w, h, label)
    if follows(want, w, h) then
        for i, probe in ipairs(frames) do
            assert(not probe, label .. ': frame ' .. i .. ' since the signal held a CONFIGURE probe')
        end
        io.stderr:write(string.format('[PASS] %s: drew %dx%d, geometry %s, no CONFIGURE, %d frames\n',
            label, w, h, show(c:geometry()), #frames))
        return true
    end
    assert(n < 40, label .. ': want geometry ' .. show(want) .. ' around ' .. w .. 'x' .. h .. ', ' .. state())
end

local function on_solved(s)
    if s ~= screen[1] or not c then return end
    frames[#frames + 1] = line(awesome._clay_tree(s), 'CONFIGURE') ~= nil
end

-- What a property::_committed_size handler sees when the record clears.
local function on_committed()
    if c._committed_size then return end
    cleared = {geometry = c:geometry(), dump = awesome._clay_tree(screen[1])}
end

local function same_box(a, b)
    return a.x == b.x and a.y == b.y and a.width == b.width and a.height == b.height
end

-- Focus the other client, then this one again, and run check on the
-- configure history once the activation configure is in it.
local function refocus(label, check)
    return {
        function()
            client.focus = other
            return true
        end,
        function(n)
            if client.focus ~= other then
                assert(n < 40, label .. ': the other client did not take focus')
                return
            end
            focused = #configures()
            client.focus = c
            return true
        end,
        function(n)
            local list = configures()
            if client.focus ~= c or #list <= focused then
                assert(n < 40, label .. ': no activation configure: ' .. state())
                return
            end
            check(list)
            io.stderr:write('[PASS] ' .. label .. ': refocused, configures {' .. table.concat(list, ', ') .. '}\n')
            return true
        end,
    }
end

-- Steps, with refocus() step lists spliced in.
local function flat(list)
    local out = {}
    for _, step in ipairs(list) do
        if type(step) == 'table' then
            for _, s in ipairs(step) do out[#out + 1] = s end
        else
            out[#out + 1] = step
        end
    end
    return out
end

local resizes = {}
local function on_request_geometry(cl, context, geo)
    if cl == c and context == 'mouse.resize' and geo and geo.width then resizes[#resizes + 1] = geo end
end

local function on_manage(cl)
    if cl.class ~= class then return end
    cl.floating = true
    cl.border_width = 2
    awful.titlebar(cl, {size = 30})
    awful.titlebar(cl, {size = 20, position = 'left'})
    cl:raise()
end

runner.run_steps(flat{
    function()
        screen[1].selected_tag.layout = awful.layout.suit.tile
        report, history = os.tmpname(), os.tmpname()
        os.remove(history)
        client.connect_signal('request::manage', on_manage)
        screen.connect_signal('clay::solved', on_solved)
        client.connect_signal('request::geometry', on_request_geometry)
        awful.spawn{binary, class .. '_other'}
        awful.spawn{binary, '--resize-on-usr1', sizes, class, report, '0', 'ff204060',
            '0', '0', '0', '0', '0', '/dev/null', history}
        return true
    end,
    -- Floating from its first frame at the 200x200 it chose, never sent a size.
    function(n)
        c = c or utils.find_client_by_class(class)
        other = other or utils.find_client_by_class(class .. '_other')
        local ok = c and other and c.floating and surface_is(200, 200)
        if not ok then
            assert(n < 40, 'client did not map floating at 200x200: ' .. (c and state() or 'no client'))
            return
        end
        for _, size in ipairs(configures()) do
            assert(size == '0 0', 'the client was configured with a size: ' .. size)
        end
        c:connect_signal('property::_committed_size', on_committed)
        cleared = nil
        g0 = c:geometry()
        io.stderr:write('[PASS] mapped floating, geometry ' .. show(g0) .. ', configures {'
            .. table.concat(configures(), ', ') .. '}\n')
        signal()
        return true
    end,
    -- Step A: never configured with a size, it draws 200x500.
    function(n)
        if not wait_follows(n, {x = g0.x, y = g0.y, width = g0.width, height = g0.height + 300},
            200, 500, 'A') then return end
        assert(cleared, 'A: no property::_committed_size handler saw the record clear')
        local _, s = line(cleared.dump, 'SURFACE')
        assert(same_box(cleared.geometry, c:geometry()) and s and s.width == 200 and s.height == 500,
            'A: the handler saw geometry ' .. show(cleared.geometry) .. ' and SURFACE ' .. show(s))
        return true
    end,
    refocus('A', function(list)
        for _, size in ipairs(list) do
            assert(size == '0 0', 'A: configured with a size after a focus change: ' .. table.concat(list, ', '))
        end
        assert(follows({x = g0.x, y = g0.y, width = g0.width, height = g0.height + 300}, 200, 500),
            'A: no longer follows after a focus change: ' .. state())
    end),
    function()
        signal()
        return true
    end,
    -- Step B: back to 200x200.
    function(n)
        if not wait_follows(n, g0, 200, 200, 'B') then return end
        c:geometry{width = g0.width + 100, height = g0.height + 100}
        return true
    end,
    -- Step C: configured to 300x300 first, it draws 300x600.
    function(n)
        local list = configures()
        local ok = list[#list] == '300 300' and surface_is(300, 300)
        if not ok then assert(n < 40, 'C: no 300x300 configure drawn: ' .. state()); return end
        g1 = c:geometry()
        asked = #list
        io.stderr:write('[PASS] C: configured and drew 300x300, geometry ' .. show(g1) .. '\n')
        signal()
        return true
    end,
    function(n)
        if not wait_follows(n, {x = g1.x, y = g1.y, width = g1.width, height = g1.height + 300},
            300, 600, 'C') then return end
        local list = configures()
        for i = asked + 1, #list do
            assert(list[i] == '300 600', 'C: configured again after drawing 300x600: ' .. table.concat(list, ', '))
        end
        g1 = c:geometry()
        return true
    end,
    refocus('C', function(list)
        local first
        for i, size in ipairs(list) do
            if size == '300 300' then
                assert(not first, 'C: sent the old 300x300 again after a focus change: ' .. table.concat(list, ', '))
                first = i
            end
        end
        assert(same_box(c:geometry(), g1), 'C: geometry ' .. show(c:geometry()) .. ' after a focus change, not '
            .. show(g1) .. ': ' .. state())
    end),
    -- A drag on the bottom-right corner resizes it to the size it asks.
    function()
        awful.mouse.append_client_mousebindings({
            awful.button({}, 3, function(cl) cl:activate{context = 'mouse_click', action = 'mouse_resize'} end),
        })
        local sg = screen[1].geometry
        local x1, y1 = g1.x + g1.width - 10, g1.y + g1.height - 10
        awful.spawn{vpointer, 'drag', tostring(x1), tostring(y1), tostring(x1 - 60), tostring(y1 - 120),
            tostring(sg.width), tostring(sg.height), '150', 'right'}
        resizes = {}
        asked = #configures()
        return true
    end,
    function(n)
        local last = resizes[#resizes]
        local g = c:geometry()
        local list = configures()
        local w, h = tostring(list[#list]):match('^(%d+) (%d+)$')
        local done = last and not mousegrabber.isrunning() and g.width == last.width
            and g.height == last.height and #list > asked and surface_is(tonumber(w), tonumber(h))
        if not done then
            assert(n < 40, string.format('drag: last asked %s, grabber %s, %s', show(last),
                tostring(mousegrabber.isrunning()), state()))
            return
        end
        for i = asked + 1, #list do
            assert(list[i] ~= '300 300', 'drag: sent the old 300x300: ' .. table.concat(list, ', '))
        end
        io.stderr:write(string.format('[PASS] drag: asked %dx%d, geometry %s, configured %s\n',
            last.width, last.height, show(g), list[#list]))
        dragged = #list
        c.floating = false
        return true
    end,
    -- Step D: tiled, it draws a size other than its cell.
    function(n)
        local list = configures()
        local w, h = tostring(list[#list]):match('^(%d+) (%d+)$')
        w, h = tonumber(w), tonumber(h)
        local ok = not c.floating and #list > dragged and surface_is(w, h)
            and not line(awesome._clay_tree(screen[1]), 'CONFIGURE')
        if not ok then assert(n < 40, 'D: not tiled at a configured cell: ' .. state()); return end
        cell = select(2, line(awesome._clay_tree(screen[1]), 'CLIENT'))
        asked = #list
        io.stderr:write('[PASS] D: tiled, CLIENT ' .. show(cell) .. '\n')
        signal()
        return true
    end,
    -- It keeps 222x333 against every configure: the probe stays, asks for
    -- the cell again and the frame keeps the cell.
    function(n)
        local dump = awesome._clay_tree(screen[1])
        local list = configures()
        local ok = line(dump, 'CONFIGURE') and surface_is(222, 333) and #list > asked
        if not ok then assert(n < 40, 'D: no CONFIGURE probe and re-sent cell: ' .. state()); return end
        local _, frame = line(dump, 'CLIENT')
        assert(frame.x == cell.x and frame.y == cell.y and frame.width == cell.width
            and frame.height == cell.height, 'D: CLIENT ' .. show(frame) .. ' is not the cell ' .. show(cell))
        assert(list[#list] == list[asked], 'D: re-sent ' .. list[#list] .. ', not the cell ' .. list[asked])
        io.stderr:write(string.format('[PASS] D: CONFIGURE probe, CLIENT stays %s, re-sent %s, geometry %s\n',
            show(cell), list[#list], show(c:geometry())))
        return true
    end,
    function()
        client.disconnect_signal('request::manage', on_manage)
        screen.disconnect_signal('clay::solved', on_solved)
        client.disconnect_signal('request::geometry', on_request_geometry)
        c:disconnect_signal('property::_committed_size', on_committed)
        c:kill()
        other:kill()
        os.remove(report)
        os.remove(history)
        return true
    end,
}, {kill_clients = false, wait_per_step = 5})
