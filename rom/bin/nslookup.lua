-- @name    nslookup
-- @desc    Resolve host names
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin); host — те саме
local prog = (arg[0] or "nslookup"):match("([^/]+)%.lua$") or "nslookup"
if #arg == 0 or arg[1] == "-h" or arg[1] == "--help" then
    io.write("usage: " .. prog .. " HOST...\n")
    os.exit(#arg == 0 and 2 or 0)
end
local failed = false
for _i, h in ipairs(arg) do
    local ip = net.resolve(h)
    if ip then print(h .. " has address " .. ip) else
        io.stderr:write(h, ": not found\n")
        failed = true
    end
end
if failed then os.exit(1) end
