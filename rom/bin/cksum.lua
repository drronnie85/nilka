-- @name    cksum
-- @desc    Print CRC-32 checksum and size
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin): cksum [FILE...] -> "crc32(hex) розмір ім'я"
local getopt = require("getopt")
local _o, files = getopt(arg, {usage = "cksum [FILE...]", desc = "CRC-32 (hex), size and name of each file"})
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

if #files == 0 then files = {"-"} end
local failed = false
for _i, f in ipairs(files) do
    local d = readInput(f, "cksum")
    if d then print(string.format("%08x %d %s", crypto.crc32(d) & 0xffffffff, #d, f)) else failed = true end
end
if failed then os.exit(1) end
