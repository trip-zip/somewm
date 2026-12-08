-- Requires its parent back, so the scan meets rellib/init.lua twice. The
-- require never runs: loading a module from inside its own load is an error.
local example = "xclip -selection clipboard"

if false then
    require("rellib")
end

return { example = example }
