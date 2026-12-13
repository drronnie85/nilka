-- @name    host
-- @desc    Resolve host names
-- @author  nilka
-- @version 1.0

-- Те саме, що nslookup
local dir = (arg[0] or ""):match("^(.*)/[^/]*$") or "/rom/bin"
dofile(dir .. "/nslookup.lua")
