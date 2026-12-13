-- @name    ifconfig
-- @desc    Network interface status
-- @author  nilka
-- @version 1.0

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
ifconfig()
