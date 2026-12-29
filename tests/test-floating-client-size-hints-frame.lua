-- A freely floating client that changes only its size hints, as a dialog
-- does when it hides a details pane, gets a frame around the size the
-- hints leave it: a max below its size shrinks the frame, a min above it
-- grows the frame, and c:geometry() follows.
-- timeout: 30
-- luacheck: globals screen awesome client
local runner = require('_runner')
local awful = require('awful')
local wibox = require('wibox')
local utils = require('_utils')

local binary = assert(utils.binary_or_skip('./build-test/test-transient-client'))
local class = 'hints_frame'
local hints = '0x0-0x120,0x260-0x0,0x0-140x0,240x0-0x0'
local c, other, history, g0, chrome_w, chrome_h

local function show(g)
    return g and string.format('%dx%d', g.width, g.height) or 'nil'
end

-- The size of the first dump line of a role of this client.
local function box(role)
    for l in awesome._clay_tree(screen[1]):gmatch('[^\n]+') do
        if l:match('^%s*' .. role .. ' ' .. class .. ' ') then
            local w, h = l:match(' box %-?%d+,%-?%d+ (%d+)x(%d+)')
            return {width = tonumber(w), height = tonumber(h)}
        end
    end
end

local function last_configure()
    local last
    local f = io.open(history)
    if not f then return 'none' end
    for l in f:lines() do last = l end
    f:close()
    return last or 'none'
end

local function state()
    return string.format('SURFACE %s, CLIENT %s, geometry %s, last configure %s, committed %s',
        show(box('SURFACE')), show(box('CLIENT')), show(c:geometry()), last_configure(),
        c._committed_size and (c._committed_size.width .. 'x' .. c._committed_size.height) or 'nil')
end

local function signal()
    awful.spawn{'kill', '-USR1', tostring(c.pid)}
end

-- The surface, the frame and c:geometry() all at w x h of content.
local function wait_frame(n, w, h, what)
    local s, f, g = box('SURFACE'), box('CLIENT'), c:geometry()
    local ok = s and f and s.width == w and s.height == h
        and f.width == w + chrome_w + 2 * c.border_width
        and f.height == h + chrome_h + 2 * c.border_width
        and g.width == w + chrome_w and g.height == h + chrome_h
    if not ok then
        assert(n < 60, what .. ': want content ' .. w .. 'x' .. h .. ', got ' .. state())
        return false
    end
    io.stderr:write('[PASS] ' .. what .. ': ' .. state() .. '\n')
    return true
end

local function on_manage(cl)
    if cl.class ~= class then return end
    cl.floating = true
    cl.border_width = 2
    awful.titlebar(cl, {size = 30}):setup {
        nil,
        {widget = wibox.widget.textbox,
            text = 'A title much wider than the shrunk floating window width'},
        nil,
        layout = wibox.layout.align.horizontal,
    }
    awful.titlebar(cl, {size = 20, position = 'left'})
end

runner.run_steps({
    function()
        screen[1].selected_tag.layout = awful.layout.suit.tile
        history = os.tmpname()
        os.remove(history)
        client.connect_signal('request::manage', on_manage)
        awful.spawn{binary, class .. '_other'}
        awful.spawn{binary, '--hints-on-usr1', hints, class, '/dev/null', '0', 'ff204060',
            '0', '0', '0', '0', '0', '/dev/null', history}
        return true
    end,
    -- Floating at the 200x200 it chose.
    function(n)
        c = c or utils.find_client_by_class(class)
        other = other or utils.find_client_by_class(class .. '_other')
        local s = c and box('SURFACE')
        if not (c and other and c.floating and s and s.width == 200 and s.height == 200) then
            assert(n < 40, 'client did not map floating at 200x200: ' .. (c and state() or 'no client'))
            return
        end
        g0 = c:geometry()
        chrome_w, chrome_h = g0.width - 200, g0.height - 200
        io.stderr:write('[PASS] mapped: ' .. state() .. '\n')
        signal()
        return true
    end,
    -- A max height below its size: the frame shrinks to it.
    function(n)
        if not wait_frame(n, 200, 120, 'max height 120') then return end
        signal()
        return true
    end,
    -- A min height above its size: the frame grows to it.
    function(n)
        if not wait_frame(n, 200, 260, 'min height 260') then return end
        signal()
        return true
    end,
    -- A max width below its size: the frame shrinks to it.
    function(n)
        if not wait_frame(n, 140, 260, 'max width 140') then return end
        signal()
        return true
    end,
    -- A min width above its size: the frame grows to it.
    function(n)
        if not wait_frame(n, 240, 260, 'min width 240') then return end
        return true
    end,
    function()
        client.disconnect_signal('request::manage', on_manage)
        c:kill()
        other:kill()
        os.remove(history)
        return true
    end,
}, {kill_clients = false, wait_per_step = 10})
