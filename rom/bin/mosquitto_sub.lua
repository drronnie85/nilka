-- @name    mosquitto_sub
-- @desc    Subscribe to MQTT topics and print messages
-- @author  nilka
-- @version 1.0

local getopt = require("getopt")
local spec = {
    usage = "mosquitto_sub [-h HOST] [-p PORT] [-u USER] [-P PASS] -t TOPIC... [-v] [-C N] [-W SEC] [-q QOS]",
    {"h", "host", "broker (default localhost)", arg = "HOST", default = "localhost"},
    {"p", "port", "port (default 1883)", arg = "PORT", default = "1883"},
    {"u", "username", "user name", arg = "USER"},
    {"P", "pw", "password", arg = "PASS"},
    {"i", "id", "client id", arg = "ID"},
    {"t", "topic", "topic (several -t allowed; + and # wildcards)", arg = "TOPIC", multi = true},
    {"q", "qos", "QoS 0..2", arg = "QOS", default = "0"},
    {"v", "verbose", "print the topic before each message"},
    {"C", "count", "exit after N messages", arg = "N"},
    {"W", "timeout", "exit after SEC seconds", arg = "SEC"},
    {nil, "help", "show this help", help = true},
    max = 0,
}
local o = getopt(arg, spec)
if o.help then io.write(getopt.help(spec, arg)) return end
if not o.topic or #o.topic == 0 then
    io.stderr:write("mosquitto_sub: need -t TOPIC\n")
    os.exit(2)
end
local c, err = mqtt.connect{host = o.host, port = tonumber(o.port), username = o.username, password = o.pw,
    client_id = o.id or ("nilka-sub-" .. sys.millis())}
if not c then
    io.stderr:write("mosquitto_sub: " .. o.host .. ": " .. tostring(err) .. "\n")
    os.exit(1)
end
for _i, t in ipairs(o.topic) do mqtt.subscribe(c, t, tonumber(o.qos)) end
local left = tonumber(o.count)
local deadline = o.timeout and sys.millis() + tonumber(o.timeout) * 1000
while true do
    local m = mqtt.receive(c)
    if m then
        if o.verbose then print(m.topic .. " " .. m.payload) else print(m.payload) end
        if left then
            left = left - 1
            if left <= 0 then break end
        end
    else
        if not mqtt.connected(c) then
            io.stderr:write("mosquitto_sub: connection lost\n")
            os.exit(1)
        end
        if deadline and sys.millis() > deadline then break end
        sys.sleep(20)
    end
end
mqtt.disconnect(c)
