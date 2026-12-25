-- @name    crontab
-- @desc    Show, install or remove the cron table
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin): crontab [-l] | -r | FILE | - (stdin). Таблиця — /etc/crontab.
local TAB = "/etc/crontab"
local a = arg[1] or "-l"

local function readAll(p, mode)
    local f = io.open(p, mode or "rb")
    if not f then return nil end
    local d = f:read("a")
    f:close()
    return d
end

if a == "-h" or a == "--help" then
    print("usage: crontab [-l] | -r | FILE | -\n  -l show, -r remove, FILE or - (stdin) - install as " .. TAB)
elseif a == "-l" then
    local d = readAll(TAB)
    if not d then
        io.stderr:write("crontab: no ", TAB, "\n")
        os.exit(1)
    end
    io.write(d)
elseif a == "-r" then
    if not os.remove(TAB) then
        io.stderr:write("crontab: ", fs.exists(TAB) and "can't remove " or "no ", TAB, "\n")
        os.exit(1)
    end
else
    local d = a == "-" and (term.stdin() ~= "none" and io.read("a") or nil) or readAll(a)
    if not d then
        io.stderr:write("crontab: ", a, ": can't open\n")
        os.exit(1)
    end
    local f = io.open(TAB, "wb")
    if not f then
        io.stderr:write("crontab: can't write ", TAB, "\n")
        os.exit(1)
    end
    f:write(d)
    f:close()
    print("crontab: installed to " .. TAB)
end
