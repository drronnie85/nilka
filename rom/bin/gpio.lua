-- @name    gpio
-- @desc    Extension pins: read, write, mode, PWM, ADC
-- @author  nilka
-- @version 1.0

-- Піни — ext (модуль розширення або власні піни плати); PIN — номер GPIO або підпис ("LED", "P3").
local USAGE = [[
usage: gpio read PIN
       gpio write PIN 0|1
       gpio mode PIN in|out|pullup|pulldown|od
       gpio pwm PIN HZ DUTY      (DUTY 0..1; HZ 0 — off)
       gpio adc PIN              (millivolts)
       gpio list
]]
local c = arg[1]
if c == nil or c == "-h" or c == "--help" then
    io.write(USAGE)
    os.exit(c and 0 or 2)
end
local function fail(msg, code)
    io.stderr:write("gpio: ", msg, "\n")
    os.exit(code or 1)
end
if not ext or not ext.available then fail("no extension pins (ext)") end
if not ext.ready() and not ext.wait(3) then fail("extension not connected (" .. ext.state() .. ")") end
local function pin(i)
    local s = arg[i]
    if not s then io.stderr:write(USAGE) os.exit(2) end
    local p = tonumber(s) or ext.find(s)
    if not p then fail("unknown pin " .. s, 2) end
    return p
end
local function ok(r)
    if not r then fail(tostring(ext.error())) end
end
if c == "read" then
    local v = ext.read(pin(2))
    if v == nil then fail(tostring(ext.error())) end
    print(v)
elseif c == "write" then
    local p, v = pin(2), arg[3]
    if v ~= "0" and v ~= "1" then fail("value must be 0 or 1", 2) end
    ok(ext.write(p, tonumber(v)))
elseif c == "mode" then
    local p, m = pin(2), arg[3]
    if not (m == "in" or m == "out" or m == "pullup" or m == "pulldown" or m == "od") then
        fail("mode: in out pullup pulldown od", 2)
    end
    ok(ext.mode(p, m))
elseif c == "pwm" then
    local p, hz, duty = pin(2), tonumber(arg[3]), tonumber(arg[4] or 0.5)
    if not hz or not duty or duty < 0 or duty > 1 then fail("pwm PIN HZ DUTY(0..1)", 2) end
    ok(ext.pwm(p, hz, duty))
elseif c == "adc" then
    local v = ext.adc(pin(2))
    if v == nil then fail(tostring(ext.error())) end
    print(v)
elseif c == "list" then
    local i = ext.info()
    if not i then fail(tostring(ext.error())) end
    for _i, p in ipairs(i.pins) do
        local caps = {}
        for _j, k in ipairs({"input", "output", "adc", "pwm"}) do
            if p[k] then caps[#caps + 1] = k end
        end
        print(string.format("%3d  %-6s %s%s", p.gpio, p.name or "", table.concat(caps, " "), p.strapping and "  (strapping)" or ""))
    end
else
    io.stderr:write("gpio: unknown command ", c, "\n", USAGE)
    os.exit(2)
end
