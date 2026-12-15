-- @name    prefs
-- @desc    Show and change OS settings (NVS)
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin): налаштування «простір/ключ» (nilka::prefs; ESP — NVS).
local USAGE = "usage: prefs [list [NS]] | get NS KEY | set NS KEY VALUE... | rm NS [KEY] | reset [--keep-wifi]\n"
local op = arg[1] or "list"

local function secret(i) -- паролі WiFi (p<хеш SSID>) і ключі хоста SSH — сховані в списку; prefs get показує (лише root)
    return i.ns == "wifi" and i.key:match("^p%x") ~= nil or i.ns == "ssh" and i.key ~= "enabled"
end

if op == "list" or op == "ls" then
    for _i, i in ipairs(prefs.list(arg[2])) do
        print(i.ns .. " " .. i.key .. " = " .. (secret(i) and "******" or i.value))
    end
elseif op == "get" and #arg == 3 then
    local v = prefs.get(arg[2], arg[3])
    if v == nil then
        io.stderr:write("prefs: ", arg[2], " ", arg[3], ": not set\n")
        os.exit(1)
    end
    print(v)
elseif op == "set" and #arg >= 4 then
    if #arg[2] > 15 or #arg[3] > 15 then
        io.stderr:write("prefs: namespace and key - up to 15 chars\n")
        os.exit(2)
    end
    if not prefs.set(arg[2], arg[3], table.concat(arg, " ", 4)) then
        io.stderr:write("prefs: can't write\n")
        os.exit(1)
    end
elseif op == "rm" and (#arg == 2 or #arg == 3) then
    local ok = #arg == 3 and prefs.remove(arg[2], arg[3]) or (#arg == 2 and prefs.clear(arg[2]))
    if not ok then print("prefs: nothing removed") end
elseif op == "reset" and (#arg == 1 or (#arg == 2 and arg[2] == "--keep-wifi")) then
    os.exit(os.execute("reset -y" .. (arg[2] and " --keep-wifi" or "")) and 0 or 1)
elseif op == "-h" or op == "--help" then
    io.write(USAGE)
else
    io.stderr:write(USAGE)
    os.exit(2)
end
