-- @name    i2cdetect
-- @desc    Scan an I2C bus of the extension pins (module or board pins)
-- @author  nilka
-- @version 1.0

-- i2cdetect [-y] [BUS [SDA SCL [HZ]]] — таблиця адрес, як у Linux. Шина — ext (модуль розширення або власні піни
-- плати, ext set_source); SDA SCL — спершу налаштувати шину.
local getopt = require("getopt")
local _o, a = getopt(arg, {
    usage = "i2cdetect [-y] [BUS [SDA SCL [HZ]]]",
    {"y", nil, "no confirmation (always; for Linux compatibility of scripts)"},
    max = 4,
})
local bus = tonumber(a[1] or 0)
if not bus or (a[2] and not a[3]) then
    io.stderr:write("usage: i2cdetect [-y] [BUS [SDA SCL [HZ]]]\n")
    os.exit(2)
end
if not ext or not ext.available then
    io.stderr:write("i2cdetect: no extension pins (ext)\n")
    os.exit(1)
end
if not ext.ready() and not ext.wait(3) then
    io.stderr:write("i2cdetect: extension not connected (" .. ext.state() .. ")\n")
    os.exit(1)
end
local function pin(s)
    return tonumber(s) or ext.find(s)
end
if a[2] then
    local sda, scl = pin(a[2]), pin(a[3])
    if not sda or not scl then
        io.stderr:write("i2cdetect: unknown pin\n")
        os.exit(2)
    end
    if not ext.i2c_begin(bus, sda, scl, tonumber(a[4]) or 100000) then
        io.stderr:write("i2cdetect: i2c_begin failed: " .. tostring(ext.error()) .. "\n")
        os.exit(1)
    end
end
local found = ext.i2c_scan(bus)
if not found then
    io.stderr:write("i2cdetect: scan failed (" .. tostring(ext.error()) .. "); set up the bus: i2cdetect BUS SDA SCL\n")
    os.exit(1)
end
local set = {}
for _i, addr in ipairs(found) do set[addr] = true end
local out = {"     0  1  2  3  4  5  6  7  8  9  a  b  c  d  e  f\n"}
for row = 0, 7 do
    out[#out + 1] = string.format("%02x:", row * 16)
    for col = 0, 15 do
        local addr = row * 16 + col
        if addr < 3 or addr > 0x77 then
            out[#out + 1] = "   "
        else
            out[#out + 1] = set[addr] and string.format(" %02x", addr) or " --"
        end
    end
    out[#out + 1] = "\n"
end
io.write(table.concat(out))
