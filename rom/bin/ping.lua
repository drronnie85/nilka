-- @name    ping
-- @desc    Send ICMP echo requests
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin). -c 0 — до ^C. Код виходу 1 — жодної відповіді.
local getopt = require("getopt")
local opts, a = getopt(arg, {
    usage = "ping [-c COUNT] [-W SEC] HOST",
    desc = "ICMP echo; -c 0 - until ^C",
    {"c", "count", "how many (default 4)", arg = "COUNT"},
    {"W", "timeout", "wait for a reply, seconds (default 1)", arg = "SEC"},
    min = 1, max = 1,
})
local count = tonumber(opts.count or 4) or 4
local wait = math.floor((tonumber(opts.timeout or 1) or 1) * 1000)
local host = a[1]
local ip = net.resolve(host)
if not ip then
    io.stderr:write("ping: ", host, ": host not found\n")
    os.exit(1)
end
print(string.format("PING %s (%s)", host, ip))
local sent, got, mn, mx, sum = 0, 0, math.huge, 0, 0
local function summary()
    local s = string.format("--- %s: %d sent, %d received, %d%% loss", host, sent, got,
        sent > 0 and (sent - got) * 100 // sent or 0)
    if got > 0 then s = s .. string.format(", time min/avg/max %d/%d/%d ms", mn, sum // got, mx) end
    print(s)
end
local ok, err = pcall(function()
    local i = 0
    while count <= 0 or i < count do
        i = i + 1
        local t0 = sys.millis()
        local rtt, ttl = net.ping(ip, wait)
        sent = sent + 1
        if rtt then
            got, sum = got + 1, sum + rtt
            mn, mx = math.min(mn, rtt), math.max(mx, rtt)
            print(string.format("reply from %s: seq=%d ttl=%d time=%d ms", ip, i, ttl, rtt))
        else
            print(string.format("timeout: seq=%d", i))
        end
        if count > 0 and i >= count then break end
        local left = 1000 - (sys.millis() - t0)
        if left > 0 then sys.sleep(left) end
    end
end)
summary() -- і після ^C (як у Linux)
if not ok and not tostring(err):find("interrupt") then error(err, 0) end
if got == 0 then os.exit(1) end
