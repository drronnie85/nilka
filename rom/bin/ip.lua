-- @name    ip
-- @desc    Network interfaces and routes (like iproute2)
-- @author  nilka
-- @version 1.0

-- ip [addr|a|link|l|route|r] — без аргументів — addr
local what = arg[1] or "addr"
local function prefix(mask)
    local n = 0
    for part in mask:gmatch("%d+") do
        local v = tonumber(part)
        while v > 0 do
            n = n + (v & 1)
            v = v >> 1
        end
    end
    return n
end

local st = wifi.state()
local info = wifi.status()
if not info.ip then info = nil end
local up = st == "connected"
local mac = wifi.mac()

local function link(n)
    print(string.format("%d: wlan0: <BROADCAST,MULTICAST%s> mtu 1500 state %s", n, up and ",UP,LOWER_UP" or "",
        up and "UP" or "DOWN"))
    print("    link/ether " .. (mac ~= "" and mac:lower() or "00:00:00:00:00:00") .. " brd ff:ff:ff:ff:ff:ff")
end

if what == "addr" or what == "a" or what == "address" then
    print("1: lo: <LOOPBACK,UP,LOWER_UP> mtu 16436 state UNKNOWN")
    print("    inet 127.0.0.1/8 scope host lo")
    link(2)
    if info then
        print(string.format("    inet %s/%d scope global wlan0", info.ip, prefix(info.netmask)))
    end
elseif what == "link" or what == "l" then
    print("1: lo: <LOOPBACK,UP,LOWER_UP> mtu 16436 state UNKNOWN")
    link(2)
elseif what == "route" or what == "r" then
    if info then
        print("default via " .. info.gateway .. " dev wlan0")
        local function octets(s)
            local t = {}
            for part in s:gmatch("%d+") do t[#t + 1] = tonumber(part) end
            return #t == 4 and t or nil
        end
        local ip, m = octets(info.ip), octets(info.netmask)
        if ip and m then
            local net = string.format("%d.%d.%d.%d", ip[1] & m[1], ip[2] & m[2], ip[3] & m[3], ip[4] & m[4])
            print(string.format("%s/%d dev wlan0 scope link src %s", net, prefix(info.netmask), info.ip))
        end
    end
else
    io.stderr:write("usage: ip [addr | link | route]\n")
    os.exit(2)
end
