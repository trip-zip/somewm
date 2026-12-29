-- Hotkeys help names "#keycode" keys by their symbol, abbreviates five or
-- more consecutive keygroup keys into a range, and leaves other merged groups
-- slash-joined.
local runner = require('_runner')
local async = require('_async')
local awful = require('awful')
local help = require('awful.hotkeys_popup.widget')

local function bind(args)
    args.modifiers, args.group, args.on_press = {'Mod4'}, 'names', function() end
    return awful.key(args)
end

runner.run_async(function()
    local s = screen[1]
    local keysym, printed = awful.keyboard.get_key_name('#10')
    assert(keysym == '1' and printed == '1', 'get_key_name("#10"): '..tostring(keysym)..', '..tostring(printed))
    for _, bad in ipairs {'#9999', '#', '#abc', '#-1'} do
        assert(awful.keyboard.get_key_name(bad) == nil, 'expected nil for '..bad)
    end
    assert(awful.keyboard.get_key_name('1') == '1', 'a digit key is named by its symbol')

    bind {keygroup='numrow', description='GROUPED'}
    for i = 10, 18 do bind {key='#'..i, description='TAG'} end
    for i = 10, 12 do bind {key='#'..i, description='SHORT'} end
    for _, k in ipairs {'a', 'b', 'c', 'd', 'e'} do bind {key=k, description='LETTERS'} end

    local expected = {
        'Super+1…0 GROUPED',
        'Super+1…9 TAG',
        'Super+1/2/3 SHORT',
        'Super+a/b/c/d/e LETTERS',
    }
    help.new {width=1200, height=600, bg='#204080', fg='#ffffff', font='Monospace 8',
        description_font='Monospace 8'}:show_help(nil, s)

    local last_dump = ''
    local ok = async.wait_for_condition(function()
        last_dump = awesome._clay_tree(s)
        for _, row in ipairs(expected) do
            if not last_dump:find(row, 1, true) then return false end
        end
        return true
    end, 5, 0.05)
    assert(ok, 'missing expected hotkeys rows in dump:\n'..last_dump)

    _keygrabber.inject('Escape', true); _keygrabber.inject('Escape', false)
    assert(async.wait_for_condition(function()
        return not awesome._clay_tree(s):find('Super+1…0 GROUPED', 1, true)
    end, 5, 0.05), 'hotkeys popup did not close on Escape')

    runner.assert_no_errors()
    runner.done()
end)
