-- @name    userdel
-- @desc    Remove a user (root)
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin): userdel NAME
local name = arg[1]
if not name or name == "-h" or name == "--help" then
    print("usage: userdel NAME")
    return
end
local ok, err = users.remove(name)
if not ok then
    io.stderr:write("userdel: " .. err .. "\n")
    os.exit(1)
end
