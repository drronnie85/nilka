-- @name    hexdump
-- @desc    Show a file as hex and text
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin): hexdump [-n N] [-s OFFSET] FILE (за замовч. перші 512 байт; -n 0 — увесь)
local getopt = require("getopt")
local opts, files = getopt(arg, {
    usage = "hexdump [-n N] [-s OFFSET] [FILE]",
    desc = "Hex and text of the first N bytes (512 by default, -n 0 - all); without FILE - stdin",
    {"n", "length", "bytes to show", arg = "N"},
    {"s", "skip", "start at OFFSET", arg = "OFFSET"},
    max = 1,
})
local function readInput(name, prog)
    if name == nil or name == "-" then
        if term.stdin() == "none" then -- немає вводу (фонова команда): не відкривати діалог
            io.stderr:write(prog, ": no input\n")
            return nil
        end
        return io.read("a") or ""
    end
    local f, err = io.open(name, "rb")
    if not f then
        io.stderr:write(prog, ": ", name, ": ", tostring(err):gsub("^[^:]*: ", ""), "\n")
        return nil
    end
    local d = f:read("a")
    f:close()
    return d
end

local d = readInput(files[1], "hexdump")
if not d then os.exit(1) end
local limit = tonumber(opts.length or 512) or 512
local off = tonumber(opts.skip or 0) or 0
local stop = limit > 0 and math.min(#d, off + limit) or #d
local out = {}
for pos = off, stop - 1, 16 do
    local chunk = d:sub(pos + 1, math.min(pos + 16, stop))
    local hex = chunk:gsub(".", function(c) return string.format(" %02x", c:byte()) end)
    local text = chunk:gsub("[^\32-\126]", ".")
    out[#out + 1] = string.format("%08x %-48s  %s", pos, hex, text)
    if #out >= 64 then io.write(table.concat(out, "\n"), "\n"); out = {} end
end
if #out > 0 then io.write(table.concat(out, "\n"), "\n") end
