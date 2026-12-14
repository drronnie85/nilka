-- @name    id
-- @desc    Print user and group ids
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin): id [-u|-g|-G|-n] [USER]
local opt, name = nil, nil
for _i, a in ipairs(arg) do
    if a == "-h" or a == "--help" then
        print("usage: id [-u|-g|-G] [-n] [USER]")
        return
    elseif a:sub(1, 1) == "-" then
        opt = (opt or "") .. a:sub(2)
    else
        name = a
    end
end
name = name or users.current()
local u = users.find(name)
if not u then
    io.stderr:write("id: '" .. name .. "': no such user\n")
    os.exit(1)
end
local gids = {}
for _i, g in ipairs(users.groups()) do
    gids[g.name] = g.gid
end
local list = users.groups_of(name)
local function gname(gid)
    for n, id in pairs(gids) do
        if id == gid then return n end
    end
    return tostring(gid)
end
opt = opt or ""
local names = opt:find("n") ~= nil
if opt:find("u") then
    print(names and u.name or u.uid)
elseif opt:find("G") then
    local out = {}
    for _i, g in ipairs(list) do
        out[#out + 1] = names and g or tostring(gids[g])
    end
    print(table.concat(out, " "))
elseif opt:find("g") then
    print(names and gname(u.gid) or u.gid)
else
    local out = {}
    for _i, g in ipairs(list) do
        out[#out + 1] = string.format("%d(%s)", gids[g] or -1, g)
    end
    print(string.format("uid=%d(%s) gid=%d(%s) groups=%s", u.uid, u.name, u.gid, gname(u.gid), table.concat(out, ",")))
end
