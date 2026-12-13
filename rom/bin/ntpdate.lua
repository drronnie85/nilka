-- @name    ntpdate
-- @desc    Set the clock from an NTP server now
-- @author  nilka
-- @version 1.0

-- ntpdate [SERVER]  (за замовчуванням pool.ntp.org)
local server = arg[1] or "pool.ntp.org"
if server == "-h" or server == "--help" then
    print("usage: ntpdate [SERVER]  (default pool.ntp.org)")
    return
end
if wifi.state() ~= "connected" then
    io.stderr:write("ntpdate: no network\n")
    os.exit(1)
end
local offset, err = sys.ntp_sync(server, 5)
if not offset then
    io.stderr:write("ntpdate: " .. server .. ": " .. tostring(err) .. "\n")
    os.exit(1)
end
print(os.date("%d %b %H:%M:%S") .. string.format(" ntpdate: adjust time server %s offset %+.3f sec", server, offset))
