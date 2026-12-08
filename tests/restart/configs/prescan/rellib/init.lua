-- Reached by require("rellib") in the fixture rc.lua. Its files are reached
-- only through requires relative to this module's own name, which the
-- pre-scan used to skip.

local sub = require(... .. ".sub")
local other = require((...) .. '.other')
local peer = require(... .. ".peer")

return { sub = sub, other = other, peer = peer }
