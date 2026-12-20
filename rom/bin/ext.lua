-- @name    ext
-- @desc    Extension pins: module over ESP-NOW or the board's own pins
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin) поверх Lua ext.*. Коди: 0, 1 — помилка, 2 — неправильні аргументи.
local USAGE = [[
usage: ext [status|on|off|pair|forget|info]   PIN: P3 (board), ext4 (module), LED
  ext mode PIN in|out|pullup|pulldown|od [V] | write PIN V | read PIN | pwm PIN HZ [DUTY%]
  ext adc PIN | watch PIN [MS] | stream PIN [MS] | events [SEC] | blink PIN [N] [MS]
  ext i2c SDA SCL [HZ] (prints BUS) | scan BUS | xfer BUS ADDR NREAD [HEX] | i2c-end BUS
  ext spi SCK MISO MOSI [HZ] [MODE] (prints BUS; - : no pin) | spi-xfer BUS CS HEX [NREAD] | spi-end BUS
  ext rx PIN [SEC] (capture OOK 433, prints durations us) | tx PIN D1 D2 ... (replay, us)
  ext uart RX TX BAUD (prints PORT; - : no pin) | send PORT TEXT | recv PORT [SEC] | uart-end PORT | shutdown
]]

-- "EXT 4" двома словами — теж назва піна
for i = #arg - 1, 1, -1 do
  if arg[i]:upper() == "EXT" and arg[i + 1]:match("^%d+$") then arg[i] = "EXT " .. table.remove(arg, i + 1) end
end
ext.keep_open() -- шини й порти живуть між командами: закривають i2c-end, spi-end, uart-end, shutdown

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

local function pin(i)
    local s = arg[i] or usage()
    return ext.pin(tonumber(s) or s) or fail("unknown pin " .. s)
end

local function bytes(s)
    return (s:gsub("%s", ""):gsub("%x%x", function(h) return string.char(tonumber(h, 16)) end))
end

local function hex(s)
    return (s:gsub("(.)", function(ch) return string.format("%02X ", ch:byte()) end))
end

local function status()
    local s = ext.status()
    print("module:  " .. (s.enabled and "on" or "off") .. ", " .. s.state .. (s.paired and (", paired " .. s.mac) or ""))
    if s.state ~= "off" then
        print(string.format("link:    channel %d, rtt %s, frames sent %d resent %d received %d dropped %d", s.channel,
            s.rtt_ms > 0 and string.format("%.2f ms", s.rtt_ms) or "-", s.sent, s.resent, s.received, s.dropped))
    end
    local i = ext.info()
    if i then
        print(string.format("device:  %s, firmware %s, %s; i2c %d, spi %d, uart %d", i.chip, i.firmware, i.mac, i.i2c,
            i.spi, i.uart))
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
elseif c == "info" or c == "pins" then
    local i = ext.info()
    if i then print(string.format("%s, firmware %s, %s; i2c %d, spi %d, uart %d", i.chip, i.firmware, i.mac, i.i2c, i.spi, i.uart)) end
    for _i, p in ipairs(ext.pins()) do
        print(string.format("  %-10s GPIO%-3d %s%s%s", p.label, p.gpio, caps(p), p.used and " [" .. p.used .. "]" or "",
            p.online and "" or " offline"))
    end
elseif c == "mode" then
    local m = arg[3]
    if not (m == "in" or m == "out" or m == "pullup" or m == "pulldown" or m == "od") then usage() end
    ok(ext.mode(pin(2), m, num(4, 0)))
elseif c == "write" then
    ok(ext.write(pin(2), num(3)))
elseif c == "read" then
    print(ok(ext.read(pin(2))))
elseif c == "pwm" then
    ok(ext.pwm(pin(2), num(3), (tonumber(arg[4] or 50) or 50) / 100))
elseif c == "adc" then
    print(ok(ext.adc(pin(2))) .. " mV")
elseif c == "watch" then
    ok(ext.watch(pin(2), num(3, 10)))
elseif c == "stream" then
    ok(ext.stream(pin(2), num(3, 100)))
elseif c == "events" then
    local ms = num(2, 10) * 1000
    local t0 = sys.millis()
    while sys.millis() - t0 < ms do
        local e = ext.event()
        if e then
            if e.type == "pin" then
                print(string.format("%10.3f  %s = %d", e.time / 1e6, e.pin, e.value))
            else
                print(string.format("%10.3f  %s = %d mV", e.time / 1e6, e.pin, e.value))
            end
        else
            sys.sleep(10)
        end
    end
elseif c == "blink" then
    -- перемикання за розкладом модуля: рівні проміжки, хоч би як ішли кадри
    local p, n, ms = pin(2), num(3, 10), num(4, 100)
    local start = ext.micros() + 100000
    for i = 0, n - 1 do ok(ext.write(p, (i + 1) % 2, start + i * ms * 1000)) end
elseif c == "i2c" then
    print(ok(ext.i2c_begin(pin(2), pin(3), num(4, 100000))))
elseif c == "i2c-end" then
    ext.i2c_end(num(2))
elseif c == "scan" then
    local found = ext.i2c_scan(num(2))
    if #found == 0 and ext.error() ~= "" then fail(ext.error()) end
    local t = {}
    for _i, x in ipairs(found) do t[#t + 1] = string.format("0x%02X", x) end
    print(#t > 0 and table.concat(t, " ") or "nothing found")
elseif c == "xfer" then
    local st, data = ext.i2c(num(2), num(3), bytes(arg[5] or ""), num(4, 0))
    if st < 0 then fail(ext.error()) end
    if st ~= 0 then fail("i2c status " .. st) end
    print(hex(data))
elseif c == "spi" then
    print(ok(ext.spi_begin(pin(2), arg[3] ~= "-" and pin(3) or nil, arg[4] ~= "-" and pin(4) or nil, num(5, 4000000),
        num(6, 0))))
elseif c == "spi-xfer" then
    print(hex(ok(ext.spi(num(2), pin(3), bytes(arg[4] or usage()), num(5, 0)))))
elseif c == "spi-end" then
    ext.spi_end(num(2))
elseif c == "rx" then
    local durs, first = ext.pulse_capture(pin(2), {timeout = num(3, 5) * 1000})
    if not durs then fail(ext.error()) end
    if #durs == 0 then
        print("nothing captured")
    else
        print("first=" .. first .. "  " .. #durs .. " edges")
        print(table.concat(durs, " "))
    end
elseif c == "tx" then
    local d = {}
    for i = 3, #arg do d[#d + 1] = math.tointeger(tonumber(arg[i])) or usage() end
    if #d == 0 then usage() end
    ok(ext.pulse_send(pin(2), d))
elseif c == "uart" then
    print(ok(ext.uart_begin(arg[2] ~= "-" and pin(2) or nil, arg[3] ~= "-" and pin(3) or nil, num(4))))
elseif c == "uart-end" then
    ext.uart_end(num(2))
elseif c == "send" then
    if not arg[3] then usage() end
    local s = table.concat(arg, " ", 3) .. "\r\n"
    if ext.uart_write(num(2), s) ~= #s then fail(ext.error()) end
elseif c == "recv" then
    local port, ms = num(2), num(3, 2) * 1000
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
