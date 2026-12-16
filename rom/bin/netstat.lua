-- @name    netstat
-- @desc    List TCP connections and listening ports
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin). Без прапорців — з'єднання; -l — хто слухає, -a — усе разом.
local getopt = require("getopt")
local opts = getopt(arg, {
    usage = "netstat [-a] [-l] [-t] [-n]",
    desc = "TCP connections of the device",
    {"a", "all", "connections and listening ports"},
    {"l", "listening", "only listening ports"},
    {"t", "tcp", "TCP (always, for compatibility)"},
    {"n", "numeric", "don't show service names"},
    max = 0,
})
local NAMES = {[21] = "ftp", [22] = "ssh", [23] = "telnet", [53] = "dns", [80] = "http", [123] = "ntp", [443] = "https",
    [1883] = "mqtt", [2222] = "ssh", [8000] = "httpd", [8080] = "http"}
local list, err = net.connections()
if not list then
    io.stderr:write("netstat: ", err, "\n")
    os.exit(1)
end
table.sort(list, function(x, y)
    if (x.state == "LISTEN") ~= (y.state == "LISTEN") then return x.state == "LISTEN" end
    if x.local_port ~= y.local_port then return x.local_port < y.local_port end
    return x.remote_ip .. x.remote_port < y.remote_ip .. y.remote_port
end)
print((string.format("%-22s %-22s %-12s %s", "Local Address", "Foreign Address", "State",
    opts.numeric and "" or "Service"):gsub("%s+$", "")))
for _i, c in ipairs(list) do
    local listen = c.state == "LISTEN"
    if opts.all or listen == (opts.listening or false) then
        local far = listen and "*:*" or c.remote_ip .. ":" .. c.remote_port
        local near = (c.local_ip == "0.0.0.0" and "*" or c.local_ip) .. ":" .. c.local_port
        local name = not opts.numeric and (NAMES[c.local_port] or NAMES[c.remote_port]) or ""
        print((string.format("%-22s %-22s %-12s %s", near, far, c.state, name):gsub("%s+$", "")))
    end
end
