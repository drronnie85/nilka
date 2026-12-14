-- @name    groups
-- @desc    Print the groups a user is in
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin): groups [USER...]
if #arg == 0 then
    print(table.concat(users.groups_of(users.current()), " "))
    return
end
for _i, name in ipairs(arg) do
    if not users.find(name) then
        io.stderr:write("groups: '" .. name .. "': no such user\n")
    else
        print(name .. " : " .. table.concat(users.groups_of(name), " "))
    end
end
