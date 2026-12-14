-- @name    timedatectl
-- @desc    Show the clock and time zone, set the time zone
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin), як у systemd: timedatectl [status | list-timezones | set-timezone ZONE].
-- ZONE — назва з list-timezones (без регістру) або POSIX TZ ("EET-2EEST,M3.5.0/3,M10.5.0/4"). Те саме —
-- Settings -> Система -> Дата й час. Синхронізувати зараз — ntpdate.
local USAGE = "usage: timedatectl [status | list-timezones | set-timezone ZONE]\n"
local sub = arg[1] or "status"

if sub == "status" then
    local tz, name = sys.timezone()
    local synced = os.time() > 1600000000 -- до першої синхронізації годинник ESP іде від 1970
    print("               Local time: " .. (synced and os.date("%a %Y-%m-%d %H:%M:%S") or "n/a"))
    print("           Universal time: " .. (synced and os.date("!%a %Y-%m-%d %H:%M:%S UTC") or "n/a"))
    print("                Time zone: " .. (name and (name .. " (" .. tz .. ")") or tz))
    print("System clock synchronized: " .. (synced and "yes" or "no"))
elseif sub == "list-timezones" then
    for _i, z in ipairs(sys.timezones()) do
        print(string.format("%-10s %s", z.name, z.tz))
    end
elseif sub == "set-timezone" and arg[2] then
    local ok, tz, err = pcall(sys.set_timezone, arg[2])
    if not ok then
        io.stderr:write("timedatectl: ", tostring(tz), "\n")
        os.exit(1)
    end
    if not tz then
        io.stderr:write("timedatectl: ", err, " (see timedatectl list-timezones)\n")
        os.exit(1)
    end
elseif sub == "-h" or sub == "--help" then
    io.write(USAGE)
else
    io.stderr:write(USAGE)
    os.exit(2)
end
