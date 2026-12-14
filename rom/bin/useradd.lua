-- @name    useradd
-- @desc    Add a user (root)
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin): useradd [-G GROUP[,GROUP]] NAME. Пароль — потім passwd NAME
local groups, name = nil, nil
local i = 1
while i <= #arg do
    local a = arg[i]
    if a == "-G" then
        i = i + 1
        groups = arg[i]
    elseif a == "-h" or a == "--help" then
        print("usage: useradd [-G GROUP[,GROUP...]] NAME   (then: passwd NAME)")
        return
    else
        name = a
    end
    i = i + 1
end
if not name then
    io.stderr:write("usage: useradd [-G GROUP[,GROUP...]] NAME\n")
    os.exit(1)
end
local ok, err = users.add(name)
if not ok then
    io.stderr:write("useradd: " .. err .. "\n")
    os.exit(1)
end
for g in (groups or ""):gmatch("[^,]+") do
    local gok, gerr = users.add_to_group(name, g)
    if not gok then io.stderr:write("useradd: " .. gerr .. "\n") end
end
