-- @name    usermod
-- @desc    Groups of a user, lock/unlock (root)
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin): usermod -aG|-rG GROUP[,GROUP] USER; -L USER — вимкнути (вхід заборонено), -U — увімкнути
local USAGE = "usage: usermod -aG GROUP[,GROUP...] USER  |  usermod -rG GROUP[,GROUP...] USER\n       usermod -L USER (lock: no login)  |  usermod -U USER (unlock)\n"
local mode, groups, name
local i = 1
while i <= #arg do
    local a = arg[i]
    if a == "-aG" or a == "-Ga" then
        mode, groups = "add", arg[i + 1]
        i = i + 1
    elseif a == "-rG" or a == "-Gr" then
        mode, groups = "remove", arg[i + 1]
        i = i + 1
    elseif a == "-a" then
        mode = "add"
    elseif a == "-r" then
        mode = "remove"
    elseif a == "-G" then
        groups = arg[i + 1]
        i = i + 1
    elseif a == "-L" or a == "-U" then
        mode = a
    elseif a == "-h" or a == "--help" then
        io.write(USAGE)
        return
    else
        name = a
    end
    i = i + 1
end
if (mode == "-L" or mode == "-U") and name then
    local ok, err = (mode == "-L" and users.disable or users.enable)(name)
    if not ok then
        io.stderr:write("usermod: " .. err .. "\n")
        os.exit(1)
    end
    return
end
if not mode or not groups or not name then
    io.stderr:write(USAGE)
    os.exit(1)
end
local fail = false
for g in groups:gmatch("[^,]+") do
    local ok, err
    if mode == "add" then
        ok, err = users.add_to_group(name, g)
    else
        ok, err = users.remove_from_group(name, g)
    end
    if not ok then
        io.stderr:write("usermod: " .. err .. "\n")
        fail = true
    end
end
if fail then os.exit(1) end
