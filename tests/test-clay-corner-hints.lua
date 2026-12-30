-- Corner allocations contain surface minima; real input follows overlap paint.
local runner=require('_runner')
local async=require('_async')
local awful=require('awful')
local utils=require('_utils')
local example=require('_clay_example')
local binary=assert(utils.binary_or_skip('./build-test/test-transient-client'))
local pointer=assert(utils.binary_or_skip('./build-test/test-virtual-pointer-client'))
local capture=require('_widget_capture')
local surface=require('gears.surface')
local s=screen[1]
runner.run_async(function()
    local clients,reports,failures,events={},{},{},{}
    local colors={'ffcc0000','ff00cc00','ff0000cc','ffcccc00'}
    s.selected_tag.layout=awful.layout.suit.corner.nw
    for count=1,3 do
        reports[count]=os.tmpname()
        awful.spawn{binary,'CORNER_HINT_'..count,reports[count],count==1 and '900' or '0',colors[count]}
        clients[count]=async.wait_for_client('CORNER_HINT_'..count,5)
        local c=assert(clients[count]);c.floating,c.shadow,c.border_width=false,false,1
        c.size_hints_honor=count==1
        for _,signal in ipairs{'button::press','button::release'} do
            c:connect_signal(signal,function(original,x,y,button,mods)
                local g=c:geometry()
                assert(original==c and x==700-g.x-c.border_width and y==100-g.y-c.border_width and button==1 and #mods==0)
                events[#events+1]=signal..':'..c.class
            end)
        end
        if count==3 then
            for i,wanted in ipairs(clients) do
                local current=awful.client.tiled(s)[i]
                if current~=wanted then current:swap(wanted) end
            end
            for _,kind in ipairs{'nw','ne','sw','se'} do
                s.selected_tag.layout=awful.layout.suit.corner[kind]
                for _,gap in ipairs{0,8} do
                    s.selected_tag.gap,s.selected_tag.gap_single_client=gap,true
                    client.focus=clients[1];clients[1]:raise()
                    utils.wait_for_solve(s)
                    local name=kind..'-'..count..'-minimum-gap'..gap
                    local dump=awesome._clay_tree(s)
                    example.save(name,dump)
                    local g=clients[1]:geometry()
                    local width,height=640,360
                    local x=kind:sub(2,2)=='w' and 0 or 640
                    local y=kind:sub(1,1)=='n' and 0 or 360
                    if g.x~=x+gap or g.y~=y+gap or g.width~=width-2-2*gap or g.height~=height-2-2*gap then
                        failures[#failures+1]=name..'-client-allocation'
                    end
                    local line=assert(dump:match('SURFACE CORNER_HINT_1 [^\n]+'))
                    local sw,sh=line:match('box %-?%d+,%-?%d+ (%d+)x(%d+)')
                    local cw,ch=utils.wait_for_configure(reports[1],sw,sh)
                    assert(sw==cw and sh==ch,'configure differs from solved surface')
                    if tonumber(sw)~=math.max(900,width-2-2*gap) then failures[#failures+1]=name..'-surface-minimum' end
                    assert(line:find('w=grow>=900',1,true),'protocol floor absent')
                    local color,visible
                    async.wait_for_condition(function()
                        local r,gc,b=capture.read(surface(root.content()),700,100)
                        color=string.format('%02x%02x%02x',r,gc,b)
                        for i,obj in ipairs(clients) do
                            if colors[i]:sub(3)==color then visible=obj; return true end
                        end
                        return false
                    end,2,0.02)
                    assert(visible,'unexpected overlap pixel: '..tostring(color))
                    events={}
                    awful.spawn{pointer,'click','700','100','1280','720','left'}
                    async.wait_for_condition(function() return #events==2 end,2,0.02)
                    local input=table.concat(events,',')
                    assert(input=='button::press:'..visible.class..',button::release:'..visible.class,
                        'paint and original-client input disagree')
                    local dir=os.getenv('SOMEWM_EXAMPLE_EVIDENCE')
                    if dir then
                        local out=assert(io.open(dir..'/'..name..'.geometry','w'))
                        out:write(string.format('client %d %d %d %d surface %s %s\n',g.x,g.y,g.width,g.height,sw,sh));out:close()
                        out=assert(io.open(dir..'/'..name..'.input','w'));out:write(color,' ',input,'\n');out:close()
                    end
                end
            end
        end
    end
    for _,c in ipairs(clients) do c:kill() end
    for _,report in ipairs(reports) do os.remove(report) end
    assert(#failures==0,table.concat(failures,', '))
    runner.done()
end)
