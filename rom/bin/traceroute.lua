-- @name    traceroute
-- @desc    Show the route to a host
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin): ICMP echo зі зростаючим TTL; вузли відповідають «час вийшов».
local getopt = require("getopt")
local opts, a = getopt(arg, {
    usage = "traceroute [-m HOPS] [-q COUNT] [-w SEC] HOST",
    desc = "The route to HOST, hop by hop (ICMP)",
    {"m", "max-hops", "stop after HOPS (default 30)", arg = "HOPS"},
    {"q", "queries", "probes per hop (default 3)", arg = "COUNT"},
    {"w", "wait", "wait for a reply, seconds (default 1)", arg = "SEC"},
    min = 1, max = 1,
})
local hops = math.max(1, math.min(255, math.floor(tonumber(opts.max_hops or 30) or 30)))
local probes = math.max(1, math.min(10, math.floor(tonumber(opts.queries or 3) or 3)))
local wait = math.floor((tonumber(opts.wait or 1) or 1) * 1000)
local ip = net.resolve(a[1])
if not ip then
    io.stderr:write("traceroute: ", a[1], ": host not found\n")
    os.exit(1)
end
print(string.format("traceroute to %s (%s), %d hops max", a[1], ip, hops))
for ttl = 1, hops do
    io.write(string.format("%2d ", ttl))
    local last, done
    for _i = 1, probes do
        local addr, rtt, reached = net.trace(ip, ttl, wait)
        if addr then
            if addr ~= last then io.write(" ", addr) end
            io.write(string.format("  %d ms", rtt))
            last, done = addr, done or reached
        else
            io.write("  *")
        end
    end
    io.write("\n")
    if done then os.exit(0) end
end
os.exit(1)
