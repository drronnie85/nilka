-- @name    i2cdetect
-- @desc    Scan an I2C bus of the extension pins (module or board pins)
-- @author  nilka
-- @version 1.0

-- i2cdetect [-y] SDA SCL [HZ] — таблиця адрес, як у Linux. Піни — ext: плати ("P3") чи модуля ("ext4").
-- "EXT 4" двома словами — теж назва піна
for i = #arg - 1, 1, -1 do
  if arg[i]:upper() == "EXT" and arg[i + 1]:match("^%d+$") then arg[i] = "EXT " .. table.remove(arg, i + 1) end
end
local getopt = require("getopt")
local USAGE = "i2cdetect [-y] SDA SCL [HZ]"
local _o, a = getopt(arg, {
    usage = USAGE,
    {"y", nil, "no confirmation (always; for Linux compatibility of scripts)"},
    max = 3,
})
local function fail(msg, code)
    io.stderr:write("i2cdetect: ", msg, "\n")
    os.exit(code or 1)
end
if not a[2] then
    io.stderr:write("usage: ", USAGE, "\n")
    os.exit(2)
end
if not ext or not ext.available then fail("no extension pins (ext)") end
local function pin(s)
    return ext.pin(tonumber(s) or s) or fail("unknown pin " .. s, 2)
end
local sda, scl = pin(a[1]), pin(a[2])
if not ext.ready(sda) and not ext.wait(3, sda) then fail("extension module not connected (" .. ext.state() .. ")") end
local bus = ext.i2c_begin(sda, scl, math.tointeger(tonumber(a[3])) or 100000)
if not bus then fail(ext.error()) end
local found = ext.i2c_scan(bus)
if #found == 0 and ext.error() ~= "" then fail(ext.error()) end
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
