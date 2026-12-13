-- @name    ext
-- @desc    Extension pins: module over ESP-NOW or the board's own pins
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin) поверх Lua ext.*. Коди: 0, 1 — помилка, 2 — неправильні аргументи.
local USAGE = [[
usage: ext [status|on|off|pair|forget|source local|module|info]
  ext mode PIN in|out|pullup|pulldown|od [V] | write PIN V | read PIN | pwm PIN HZ [DUTY%]
  ext adc PIN | watch PIN [MS] | stream PIN [MS] | events [SEC] | blink PIN [N] [MS]
  ext i2c BUS SDA SCL [HZ] | scan [BUS] | xfer BUS ADDR NREAD [HEX]
  ext uart PORT RX TX BAUD | send PORT TEXT | recv PORT [SEC] | shutdown
]]

local function usage()
    io.stderr:write(USAGE)
    os.exit(2)
end

local function fail(msg)
    io.stderr:write("ext: ", msg ~= "" and msg or "failed", "\n")
    os.exit(1)
end

local function ok(r)
    if not r then fail(ext.error()) end
    return r
end

local function num(i, def)
    local s = arg[i]
    if s == nil then
        if def == nil then usage() end
        return def
    end
    return math.tointeger(tonumber(s)) or usage()
end

local function status()
    local s = ext.status()
    if s.has_local then print("source:  " .. (s.source == "local" and "local pins" or "module")) end
    print("module:  " .. (s.enabled and "on" or "off") .. ", " .. s.state .. (s.paired and (", paired " .. s.mac) or ""))
    if s.state ~= "off" then
        print(string.format("link:    channel %d, rtt %s, frames sent %d resent %d received %d dropped %d", s.channel,
            s.rtt_ms > 0 and string.format("%.2f ms", s.rtt_ms) or "-", s.sent, s.resent, s.received, s.dropped))
    end
    local i = ext.info()
    if i then
        print(string.format("device:  %s, firmware %s, %s; pins %d, i2c %d, uart %d", i.chip, i.firmware, i.mac,
            #i.pins, i.i2c, i.uart))
    end
    local e = ext.error()
    if e ~= "" then print("error:   " .. e) end
end

local function caps(p)
    local t = {}
    for _i, k in ipairs({"input", "output", "adc", "pwm", "strapping"}) do
        if p[k] then t[#t + 1] = k == "input" and "in" or k == "output" and "out" or k end
    end
    return table.concat(t, " ")
end

local c = arg[1] or "status"
if c == "status" then
    status()
elseif c == "on" or c == "off" then
    ext.set_enabled(c == "on")
elseif c == "pair" then
    local before = ext.status().pairings
    ext.pair()
    print("pairing 60 s: hold BOOT on the module for 2 s (a new module is ready by itself). ^C to stop")
    local okp = pcall(function()
        local t0 = sys.millis()
        while ext.state() == "pairing" and sys.millis() - t0 < 61000 do sys.sleep(100) end
    end)
    if ext.state() == "pairing" then ext.pair_stop() end
    if not okp then os.exit(130) end
    if ext.status().pairings == before then fail("no module answered") end
    print("paired with " .. ext.status().mac .. ", connecting...")
    for _i = 1, 50 do
        if ext.state() == "connected" then break end
        sys.sleep(100)
    end
    status()
elseif c == "forget" then
    ext.forget()
elseif c == "source" then
    if arg[2] ~= "local" and arg[2] ~= "module" then usage() end
    if not ext.set_source(arg[2]) then fail("this board has no extension pins") end
elseif c == "info" or c == "pins" then
    local i = ext.info()
    if not i then fail(ext.error() ~= "" and ext.error() or "not connected") end
    print(string.format("%s, firmware %s, %s; i2c %d, uart %d", i.chip, i.firmware, i.mac, i.i2c, i.uart))
    for _i, p in ipairs(i.pins) do print(string.format("  %-3d %-7s %s", p.gpio, p.name, caps(p))) end
elseif c == "mode" then
    local m = arg[3]
    if not (m == "in" or m == "out" or m == "pullup" or m == "pulldown" or m == "od") then usage() end
    ok(ext.mode(num(2), m, num(4, 0)))
elseif c == "write" then
    ok(ext.write(num(2), num(3)))
elseif c == "read" then
    print(ok(ext.read(num(2))))
elseif c == "pwm" then
    ok(ext.pwm(num(2), num(3), (tonumber(arg[4] or 50) or 50) / 100))
elseif c == "adc" then
    print(ok(ext.adc(num(2))) .. " mV")
elseif c == "watch" then
    ok(ext.watch(num(2), num(3, 10)))
elseif c == "stream" then
    ok(ext.stream(num(2), num(3, 100)))
elseif c == "events" then
    local ms = num(2, 10) * 1000
    local t0 = sys.millis()
    while sys.millis() - t0 < ms do
        local e = ext.event()
        if e then
            if e.type == "pin" then
                print(string.format("%10.3f  pin %d = %d", e.time / 1e6, e.pin, e.value))
            else
                print(string.format("%10.3f  adc %d = %d mV", e.time / 1e6, e.pin, e.value))
            end
        else
            sys.sleep(10)
        end
    end
elseif c == "blink" then
    -- перемикання за розкладом модуля: рівні проміжки, хоч би як ішли кадри
    local pin, n, ms = num(2), num(3, 10), num(4, 100)
    local start = ext.micros() + 100000
    for i = 0, n - 1 do ok(ext.write(pin, (i + 1) % 2, start + i * ms * 1000)) end
elseif c == "i2c" then
    if arg[6] and num(6) == 0 then
        ext.i2c_end(num(2))
    else
        ok(ext.i2c_begin(num(2), num(3), num(4), num(6, 100000)))
    end
elseif c == "scan" then
    local found = ext.i2c_scan(num(2, 0))
    if #found == 0 and ext.error() ~= "" then fail(ext.error()) end
    local t = {}
    for _i, x in ipairs(found) do t[#t + 1] = string.format("0x%02X", x) end
    print(#t > 0 and table.concat(t, " ") or "nothing found")
elseif c == "xfer" then
    local wr = {}
    for h in (arg[5] or ""):gmatch("%x%x") do wr[#wr + 1] = string.char(tonumber(h, 16)) end
    wr = table.concat(wr)
    local st, data = ext.i2c(num(2), num(3), wr, num(4, 0))
    if st < 0 then fail(ext.error()) end
    if st ~= 0 then fail("i2c status " .. st) end
    print((data:gsub(".", function(ch) return string.format("%02X ", ch:byte()) end)))
elseif c == "uart" then
    if num(5) == 0 then
        ext.uart_end(num(2))
    else
        ok(ext.uart_begin(num(2), num(3), num(4), num(5)))
    end
elseif c == "send" then
    if not arg[3] then usage() end
    local s = table.concat(arg, " ", 3) .. "\r\n"
    if ext.uart_write(num(2), s) ~= #s then fail(ext.error()) end
elseif c == "recv" then
    local port, ms = num(2, 0), num(3, 2) * 1000
    local t0 = sys.millis()
    while sys.millis() - t0 < ms do
        local d = ext.uart_read(port, 128)
        if #d > 0 then io.write(d) else sys.sleep(10) end
    end
elseif c == "shutdown" then
    ext.shutdown()
elseif c == "-h" or c == "--help" then
    io.write(USAGE)
else
    usage()
end
