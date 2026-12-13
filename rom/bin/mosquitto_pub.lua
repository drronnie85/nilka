-- @name    mosquitto_pub
-- @desc    Publish an MQTT message
-- @author  nilka
-- @version 1.0

local getopt = require("getopt")
local spec = {
    usage = "mosquitto_pub [-h HOST] [-p PORT] [-u USER] [-P PASS] -t TOPIC (-m MSG | -s) [-q QOS] [-r]",
    {"h", "host", "broker (default localhost)", arg = "HOST", default = "localhost"},
    {"p", "port", "port (default 1883)", arg = "PORT", default = "1883"},
    {"u", "username", "user name", arg = "USER"},
    {"P", "pw", "password", arg = "PASS"},
    {"i", "id", "client id", arg = "ID"},
    {"t", "topic", "topic", arg = "TOPIC"},
    {"m", "message", "message", arg = "MSG"},
    {"s", "stdin-file", "message from stdin"},
    {"n", "null-message", "empty message"},
    {"q", "qos", "QoS 0..2", arg = "QOS", default = "0"},
    {"r", "retain", "retained message"},
    {nil, "help", "show this help", help = true},
    max = 0,
}
local o = getopt(arg, spec)
if o.help then io.write(getopt.help(spec, arg)) return end
if not o.topic or not (o.message or o.stdin_file or o.null_message) then
    io.stderr:write("mosquitto_pub: need -t TOPIC and -m MSG (or -s / -n)\n")
    os.exit(2)
end
local msg = o.message or ""
if o.stdin_file then msg = io.read("a") or "" end
local c, err = mqtt.connect{host = o.host, port = tonumber(o.port), username = o.username, password = o.pw,
    client_id = o.id or ("nilka-pub-" .. sys.millis())}
if not c then
    io.stderr:write("mosquitto_pub: " .. o.host .. ": " .. tostring(err) .. "\n")
    os.exit(1)
end
mqtt.publish(c, o.topic, msg, tonumber(o.qos), o.retain and true or false)
-- дати відправитись (QoS 1/2 — підтвердження)
local t0 = sys.millis()
while sys.millis() - t0 < (tonumber(o.qos) > 0 and 500 or 100) do
    mqtt.receive(c)
    sys.sleep(20)
end
mqtt.disconnect(c)
