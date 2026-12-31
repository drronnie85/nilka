-- @name    base64
-- @desc    Base64 encode or decode
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin): base64 [-d] [FILE]
local getopt = require("getopt")
local opts, files = getopt(arg, {
    usage = "base64 [-d] [FILE]",
    desc = "Encode to Base64 (lines of 76) or decode with -d; without FILE - stdin",
    {"d", "decode", "decode"},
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

if not opts.decode and files[1] and files[1] ~= "-" then -- файл — частинами: великий у пам'ять не влізе
    local f, err = io.open(files[1], "rb")
    if not f then
        io.stderr:write("base64: ", files[1], ": ", tostring(err):gsub("^[^:]*: ", ""), "\n")
        os.exit(1)
    end
    for d in f:lines(57) do print(crypto.base64_encode(d)) end
    f:close()
    return
end

if opts.decode then -- теж частинами; закінчення групи з 4 символів — до наступної
    local f, err, all
    if files[1] and files[1] ~= "-" then
        f, err = io.open(files[1], "rb")
        if not f then
            io.stderr:write("base64: ", files[1], ": ", tostring(err):gsub("^[^:]*: ", ""), "\n")
            os.exit(1)
        end
    elseif term.stdin() == "none" then
        io.stderr:write("base64: no input\n")
        os.exit(1)
    else
        all = io.read("a") or "" -- конвеєр і так у пам'яті
    end
    local rest, at = "", 1
    while true do
        local d
        if f then
            d = f:read(2048)
        elseif at <= #all then
            d = all:sub(at, at + 2047)
            at = at + 2048
        end
        rest = rest .. (d or ""):gsub("%s", "")
        local n = d and #rest // 4 * 4 or #rest
        local r = crypto.base64_decode(rest:sub(1, n))
        if not r then
            io.stderr:write("base64: invalid input\n")
            os.exit(1)
        end
        io.write(r)
        rest = rest:sub(n + 1)
        if not d then break end
    end
    if f then f:close() end
    return
end

local d = readInput(files[1], "base64")
if not d then os.exit(1) end
local e = crypto.base64_encode(d)
for i = 1, #e, 76 do print(e:sub(i, i + 75)) end
