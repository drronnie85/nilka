-- @name    wifi
-- @desc    WiFi: status, scan, connect
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin). Через сервіс network: паролі запам'ятовуються, автопідключення.
local USAGE = "usage: wifi [status|on|off|scan|connect SSID [PASS]|disconnect|forget SSID|txpower [DBM|default]\n" ..
    "            |setup [on|off|password [PASS]]|fallback [on|off]]\n"
local function ifconfig()
    local st = wifi.state()
    print("wlan0  " .. (st == "off" and "Off" or st == "disconnected" and "Disconnected"
        or st == "connecting" and "Connecting" or "Connected"))
    local mac = wifi.mac()
    if mac ~= "" then print("       HWaddr " .. mac) end
    if st == "connected" then
        print(string.format("       inet %s  ssid %s  rssi %d dBm", wifi.ip(), wifi.ssid(), wifi.rssi()))
    end
end

local function show_setup()
    local s = wifi.setup()
    if not s.active then
        print("setup AP is off" .. (s.fallback and " (starts by itself when there is no network)" or ""))
        return
    end
    print("ap0    " .. s.ssid .. (s.password and "  password " .. s.password or ""))
    print("       inet " .. s.ip .. "  http://" .. s.ip)
end

local sub = arg[1] or "status"
if sub == "status" then
    ifconfig()
    if wifi.setup().active then show_setup() end
elseif sub == "on" or sub == "off" then
    local ok, err = wifi.set_enabled(sub == "on")
    if not ok then
        io.stderr:write("wifi: ", err, " (reboot: WiFi will turn on at start)\n")
        os.exit(1)
    end
elseif sub == "scan" then
    local nets, err = wifi.scan()
    if not nets then
        io.stderr:write("wifi: ", err == "wifi is off" and "off (wifi on)" or err, "\n")
        os.exit(1)
    end
    for _i, w in ipairs(nets) do
        print(string.format("%4d dBm  ch%-2d  %-9s %s%s", w.rssi, w.channel, w.security, w.ssid, w.saved and "  [saved]" or ""))
    end
elseif sub == "connect" and arg[2] then
    local ok, err = wifi.connect(arg[2], arg[3])
    if not ok then
        io.stderr:write("wifi: ", tostring(err), "\n")
        os.exit(1)
    end
    print("connected, ip " .. wifi.ip())
elseif sub == "disconnect" then
    wifi.disconnect()
elseif sub == "forget" and arg[2] then
    wifi.forget(arg[2])
elseif sub == "txpower" then -- сила передавача: 2..19.5 дБм, default — як у ядра (Параметри -> Зв'язок -> WiFi -> Сила)
    if not arg[2] then
        local p = wifi.txpower()
        print(p and string.format("%.2f dBm", p) or "default")
    else
        local v = arg[2] == "default" and 0 or tonumber(arg[2])
        if not v then
            io.stderr:write(USAGE)
            os.exit(2)
        end
        local ok, err = pcall(wifi.set_txpower, v)
        if not ok then
            io.stderr:write("wifi: ", tostring(err), "\n")
            os.exit(1)
        end
    end
elseif sub == "setup" then -- точка доступу зі сторінкою вибору мережі
    if arg[2] == "password" then -- без PASS — повернути типовий
        local ok, err = wifi.set_setup_password(arg[3] or "")
        if not ok then
            io.stderr:write("wifi: ", err, "\n")
            os.exit(1)
        end
    elseif arg[2] == "on" or arg[2] == "off" then
        wifi.set_setup(arg[2] == "on")
        for _i = 1, 30 do
            if wifi.setup().active == (arg[2] == "on") then break end
            sys.sleep(100)
        end
        show_setup()
    elseif not arg[2] then
        show_setup()
    else
        io.stderr:write(USAGE)
        os.exit(2)
    end
elseif sub == "fallback" then
    if arg[2] == "on" or arg[2] == "off" then wifi.set_fallback(arg[2] == "on") end
    print("fallback " .. (wifi.setup().fallback and "on" or "off"))
elseif sub == "-h" or sub == "--help" then
    io.write(USAGE)
else
    io.stderr:write(USAGE)
    os.exit(2)
end
