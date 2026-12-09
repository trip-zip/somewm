describe("somewm.memory", function()
    local saved_awesome, saved_memory, saved_somewm
    before_each(function()
        saved_awesome = _G.awesome
        saved_memory = package.loaded["somewm.memory"]
        saved_somewm = package.loaded.somewm
        package.loaded["somewm.memory"] = nil
        package.loaded.somewm = nil
    end)
    after_each(function()
        _G.awesome = saved_awesome
        package.loaded["somewm.memory"] = saved_memory
        package.loaded.somewm = saved_somewm
    end)

    it("returns the table awesome._memory_stats returns", function()
        local marker = {}
        _G.awesome = {_memory_stats = function() return marker end}
        assert.equals(marker, require("somewm.memory").stats())
    end)

    it("is the memory field of the somewm namespace", function()
        _G.awesome = {_memory_stats = function() return {} end}
        assert.equals(require("somewm.memory"), require("somewm").memory)
    end)
end)
