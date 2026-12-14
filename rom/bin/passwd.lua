-- @name    passwd
-- @desc    Change a user's password
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin): passwd [USER]. Свій — зі старим паролем; чужий — лише root.
local name = arg[1]
if name == "-h" or name == "--help" then
    print("usage: passwd [USER]")
    return
end
local me = users.current()
name = name or me
if not users.find(name) then
    io.stderr:write("passwd: user '" .. name .. "' does not exist\n")
    os.exit(1)
end
if name ~= me and not users.is_root() then
    io.stderr:write("passwd: you may not change the password for " .. name .. " (need root)\n")
    os.exit(1)
end
print("Changing password for " .. name .. ".")
local old
if not users.is_root() then
    old = term.getpass("Current password: ")
    if not old then os.exit(1) end
end
local p1 = term.getpass("New password: ")
if not p1 then os.exit(1) end
if p1 == "" then
    io.stderr:write("passwd: empty password\n")
    os.exit(1)
end
local p2 = term.getpass("Retype new password: ")
if p1 ~= p2 then
    io.stderr:write("passwd: passwords do not match\n")
    os.exit(1)
end
local ok, err = users.set_password(name, p1, old)
if not ok then
    io.stderr:write("passwd: " .. err .. "\n")
    os.exit(1)
end
print("passwd: password updated")
