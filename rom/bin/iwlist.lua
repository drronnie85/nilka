-- @name    iwlist
-- @desc    Scan WiFi networks (like iwlist wlan0 scan)
-- @author  nilka
-- @version 1.0

-- iwlist [wlan0] scan|scanning
local a = arg
if a[1] == "wlan0" then table.remove(a, 1) end
if a[1] ~= "scan" and a[1] ~= "scanning" then
    io.stderr:write("usage: iwlist [wlan0] scan\n")
    os.exit(2)
end
local list, err = wifi.scan()
if not list then
    io.stderr:write("iwlist: " .. tostring(err) .. "\n")
    os.exit(1)
end
if #list == 0 then
    print("wlan0     No scan results")
    return
end
print("wlan0     Scan completed :")
for i, n in ipairs(list) do
    print(string.format("          Cell %02d", i))
    print(string.format('                    ESSID:"%s"', n.ssid))
    print(string.format("                    Channel:%d", n.channel))
    -- якість як у iwlist: -110..-40 дБм -> 0..70
    local q = math.max(0, math.min(70, n.rssi + 110))
    print(string.format("                    Quality=%d/70  Signal level=%d dBm", q, n.rssi))
    print("                    Encryption key:" .. (n.secure and "on" or "off") .. "  (" .. n.security .. ")"
        .. (n.saved and "  [saved]" or ""))
end
