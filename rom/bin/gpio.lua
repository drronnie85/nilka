-- @name    gpio
-- @desc    Extension pins: read, write, mode, PWM, ADC
-- @author  nilka
-- @version 1.0

-- Піни — ext: плати ("P3") і модуля розширення ("EXT 4", ext4, "LED"; просто число — теж модуль).
-- "EXT 4" двома словами — теж назва піна
for i = #arg - 1, 1, -1 do
  if arg[i]:upper() == "EXT" and arg[i + 1]:match("^%d+$") then arg[i] = "EXT " .. table.remove(arg, i + 1) end
end
local USAGE = [[
usage: gpio read PIN
       gpio write PIN 0|1
       gpio mode PIN in|out|pullup|pulldown|od
       gpio pwm PIN HZ DUTY      (DUTY 0..1; HZ 0 — off)
       gpio adc PIN              (millivolts)
       gpio list
PIN: P3 (board), ext4 (extension module), LED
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
local function pin(i)
    local s = arg[i]
    if not s then io.stderr:write(USAGE) os.exit(2) end
    local p = ext.pin(tonumber(s) or s)
    if not p then fail("unknown pin " .. s, 2) end
    if not ext.ready(p) and not ext.wait(3, p) then fail("extension module not connected (" .. ext.state() .. ")") end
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
    local list = ext.pins()
    if #list == 0 then fail("no pins: pair a module (ext pair)") end
    for _i, p in ipairs(list) do
        local caps = {}
        for _j, k in ipairs({"input", "output", "adc", "pwm"}) do
            if p[k] then caps[#caps + 1] = k end
        end
        print(string.format("%-10s GPIO%-3d %s%s%s%s", p.label, p.gpio, table.concat(caps, " "), p.strapping and " (strapping)" or "",
            p.used and " [" .. p.used .. "]" or "", p.online and "" or " offline"))
    end
else
    io.stderr:write("gpio: unknown command ", c, "\n", USAGE)
    os.exit(2)
end
