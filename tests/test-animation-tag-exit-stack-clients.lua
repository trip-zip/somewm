-- On a tag switch every tiled client runs its exit, the ones in the stack
-- column included. Their column leaves in the same frame.
-- timeout: 40
local runner = require('_runner')
local async = require('_async')
local awful = require('awful')
local beautiful = require('beautiful')
local utils = require('_utils')
local binary = assert(utils.binary_or_skip('./build-test/test-transient-client'))
local s = screen[1]

-- The first realized command of a client: its surface when settled, the
-- clip of its frame while it exits. An exiting element has no name in the
-- declared part of the dump.
local function client_box(class)
    for line in awesome._clay_tree(s):gmatch('[^\n]+') do
        local w, h = line:match('box %-?%d+,%-?%d+ (%d+)x(%d+) rbox .- client ' .. class .. '$')
        if w then return tonumber(w), tonumber(h) end
    end
end

runner.run_async(function()
    local t1 = s.tags[1]
    local t2 = s.tags[2] or awful.tag.add('two', {screen = s, layout = awful.layout.suit.tile})
    t1.layout = awful.layout.suit.tile
    t1.master_width_factor, t1.gap = 0.5, 0
    t1:view_only()
    beautiful.animation_tag_duration = 1.5

    local classes = {'STACK_EXIT_A', 'STACK_EXIT_B', 'STACK_EXIT_C'}
    local reports, events, settled = {}, {}, {}
    for i, class in ipairs(classes) do
        reports[i] = os.tmpname()
        awful.spawn {binary, class, reports[i], '0', 'ff204060', '0'}
        assert(async.wait_for_condition(function() return utils.find_client_by_class(class) end, 3, 0.02),
            class .. ' did not map')
        local c = utils.find_client_by_class(class)
        c.floating, c.shadow, c.border_width = false, false, 0
        events[class] = ''
        c:connect_signal('animation::start', function() events[class] = events[class] .. 's' end)
        c:connect_signal('animation::end', function() events[class] = events[class] .. 'e' end)
    end
    -- Past every entrance, with the boxes settled.
    async.sleep(2)
    for _, class in ipairs(classes) do
        settled[class] = {client_box(class)}
        assert(settled[class][1], class .. ' is not in the tree\n' .. awesome._clay_tree(s))
        events[class] = ''
    end
    local function text()
        local parts = {}
        for _, class in ipairs(classes) do parts[#parts + 1] = class .. '=' .. events[class] end
        return table.concat(parts, ' ')
    end

    t2:view_only()
    async.sleep(0.5)
    -- A third of the way through, each client is still drawn and smaller.
    for _, class in ipairs(classes) do
        local w, h = client_box(class)
        assert(w, class .. ' left the tree at once on the tag switch: ' .. text()
            .. '\n' .. awesome._clay_tree(s))
        assert(w < settled[class][1] or h < settled[class][2],
            string.format('%s is not shrinking out: %dx%d of %dx%d', class, w, h,
                settled[class][1], settled[class][2]))
        assert(events[class] == 's', class .. ' did not start its exit: ' .. text())
    end
    assert(async.wait_for_condition(function()
        for _, class in ipairs(classes) do
            if events[class] ~= 'se' or client_box(class) then return false end
        end
        return true
    end, 2.5, 0.05), 'the exits did not finish: ' .. text())

    t1:view_only()
    beautiful.animation_tag_duration = nil
    async.sleep(0.2)
    for _, c in ipairs(client.get()) do c:kill() end
    assert(async.wait_for_condition(function() return #client.get() == 0 end, 3, 0.02))
    for _, path in ipairs(reports) do os.remove(path) end
    runner.done()
end)
