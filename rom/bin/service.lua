-- @name    service
-- @desc    Manage services: built-in and Lua (/etc/services.d)
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin). Коди виходу: 0 — готово, 1 — помилка, 2 — неправильні аргументи,
-- 3 — `status` сервісу, що не працює (як у systemd/LSB).
local USAGE = [[
usage: service [list]
       service NAME status|start|stop|restart|log [N]
       service NAME enable|disable [--now]   (boot autostart; --now: also start/stop)
       service NAME restart-policy no|on-failure|always
       service add [-u USER] [-s] [-m] SCRIPT [NAME]   (Lua service: enabled and started; runs as USER, default root;
                                                  -s — may show on the screen, -m — may use the microphone)
       service remove NAME
       service reload              (re-read /etc/services.d)
]]

local function die(msg, code)
    io.stderr:write("service: ", msg, "\n")
    os.exit(code or 1)
end

-- Виклик service.* без трасування: відмова (не root) — просто повідомлення
local function try(f, ...)
    local r = table.pack(pcall(f, ...))
    if not r[1] then
        return nil, (tostring(r[2]):gsub("^[^\n]-:%d+: ", ""))
    end
    return table.unpack(r, 2, r.n)
end

local function usage()
    io.stderr:write(USAGE)
    os.exit(2)
end

local function hms(s)
    if s >= 86400 then
        return string.format("%dd%02d:%02d", s // 86400, s // 3600 % 24, s // 60 % 60)
    end
    return string.format("%02d:%02d:%02d", s // 3600, s // 60 % 60, s % 60)
end

-- Рядок рівно на w символів (UTF-8)
local function fit(s, w)
    local n = utf8.len(s) or #s
    if n > w then return s:sub(1, (utf8.offset(s, w + 1) or #s + 1) - 1) end
    return s .. string.rep(" ", w - n)
end

local function printShort(i)
    -- [ + ] — увімкнено (вбудований) / автозапуск (Lua); * — Lua-сервіс
    print(string.format(" [ %s ] %s %-10s %s %s", i.enabled and "+" or "-", i.builtin and " " or "*", i.name,
        fit(i.desc, 30), i.status))
end

local function printFull(i)
    print(i.name .. " - " .. i.desc)
    if i.builtin then
        print("   Active: " .. (i.enabled and "running" or "stopped"))
        print("   Status: " .. i.status)
        return
    end
    print("   Script: " .. i.script .. (i.args ~= "" and " " .. i.args or ""))
    print("   Boot:   " .. (i.enabled and "enabled" or "disabled"))
    print("   Restart: " .. i.restart)
    print("   User:   " .. i.user)
    print("   Screen: " .. (i.screen and "yes" or "no"))
    if i.mic then print("   Mic:    yes") end
    local active = "   Active: " .. i.state
    if i.since > 0 then active = active .. " (" .. hms(i.since) .. " ago)" end
    if i.restarts > 0 then active = active .. ", restarts: " .. i.restarts end
    if i.pid > 0 then active = active .. ", pid " .. i.pid end
    print(active)
    if i.status ~= i.state then print("   Status: " .. i.status) end
end

-- Рядки системного журналу цього сервісу ("[NAME] ..." і "[svc] NAME...")
local function printLog(name, last)
    local lines = {}
    local tag, tag2, tag3 = "] [" .. name .. "] ", "[svc] " .. name .. ":", "[svc] start " .. name .. " "
    for l in sys.syslog():gmatch("[^\n]+") do
        if l:find(tag, 1, true) or l:find(tag2, 1, true) or l:find(tag3, 1, true) then lines[#lines + 1] = l end
    end
    for k = math.max(1, #lines - last + 1), #lines do print(lines[k]) end
end

local a1 = arg[1]
if a1 == nil or a1 == "list" or a1 == "--status-all" or a1 == "-l" then
    for _i, i in ipairs(service.all()) do printShort(i) end
    os.exit(0)
end
if a1 == "help" or a1 == "-h" or a1 == "--help" then
    io.write(USAGE)
    os.exit(0)
end
if a1 == "reload" then
    local ok, err = try(service.reload)
    if err then die(err) end
    os.exit(0)
end
if a1 == "add" then
    local opts, k = {screen = false, mic = false}, 2
    while arg[k] == "-u" or arg[k] == "-s" or arg[k] == "-m" do
        if arg[k] == "-u" then
            opts.user, k = arg[k + 1], k + 2
        else
            opts[arg[k] == "-s" and "screen" or "mic"], k = true, k + 1
        end
    end
    if not arg[k] then usage() end
    local name, err = try(service.add, arg[k], arg[k + 1], opts)
    if not name then die(err) end
    print(string.format("%s: added (/etc/services.d/%s), started", name, name))
    os.exit(0)
end
if a1 == "remove" or a1 == "rm" then
    if not arg[2] then usage() end
    local ok, err = try(service.remove, arg[2])
    if not ok then die(err) end
    print(arg[2] .. ": removed")
    os.exit(0)
end

local name = a1
local info = service.info(name)
if not info then die(name .. ": unknown service") end
local act = arg[2] or "status"
local ok, err
if act == "status" then
    printFull(info)
    os.exit(info.running and 0 or 3)
elseif act == "log" then
    printLog(name, tonumber(arg[3]) or 20)
    os.exit(0)
elseif act == "start" then
    ok, err = try(service.start, name)
elseif act == "stop" then
    ok, err = try(service.stop, name)
    if ok and not info.builtin and not service.wait_stopped(name, 6000) then
        print(name .. ": still stopping")
    end
elseif act == "restart" then
    ok, err = try(service.restart, name)
elseif act == "enable" or act == "disable" then
    local now = arg[3] == "--now"
    if arg[3] and not now then usage() end
    if act == "enable" then
        ok, err = try(service.enable, name, now)
    else
        ok, err = try(service.disable, name, now)
    end
elseif act == "restart-policy" then
    if not arg[3] then usage() end
    ok, err = try(service.set_restart, name, arg[3])
else
    usage()
end
if not ok then die(err) end
sys.sleep(50)
info = service.info(name) or info
if info.builtin then
    print(name .. ": " .. (info.enabled and "started" or "stopped"))
else
    print(name .. ": " .. info.state .. (info.enabled and ", enabled at boot" or ", disabled at boot"))
end
