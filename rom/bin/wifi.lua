-- @name    wifi
-- @desc    WiFi: status, scan, connect
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin). Через сервіс network: паролі запам'ятовуються, автопідключення.
local USAGE = "usage: wifi [status|on|off|scan|connect SSID [PASS]|disconnect|forget SSID|txpower [DBM|default]]\n"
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

local sub = arg[1] or "status"
if sub == "status" then
    ifconfig()
elseif sub == "on" or sub == "off" then
    wifi.set_enabled(sub == "on")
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
elseif sub == "txpower" then -- сила передавача: 2..19.5 дБм, default — як у ядра (Settings -> Мережа -> WiFi -> Сила)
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
elseif sub == "-h" or sub == "--help" then
    io.write(USAGE)
else
    io.stderr:write(USAGE)
    os.exit(2)
end
