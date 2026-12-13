-- @name    more
-- @desc    View text page by page
-- @author  nilka
-- @version 1.0

-- Те саме, що less
local dir = (arg[0] or ""):match("^(.*)/[^/]*$") or "/rom/bin"
dofile(dir .. "/less.lua")
