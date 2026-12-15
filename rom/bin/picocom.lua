-- @name    picocom
-- @desc    Serial terminal for the board UART
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin): термінал у UART плати (/dev/ttyS2 — той самий порт, що Lua serial.*).
--   picocom [-b BAUD] [--rx PIN --tx PIN] [-e] [DEVICE] [BAUD]
-- Байти з порту — на екран як є, клавіші — у порт (Enter — CR, -c LF/CRLF — інакше). Вихід: Ctrl-A Ctrl-X
-- (або ^C — перериває скрипт); Ctrl-A Ctrl-A — надіслати сам Ctrl-A. Коди: 0, 1 — помилка, 2 — аргументи.
local getopt = require("getopt")

local function die(msg, code)
    io.stderr:write("picocom: ", msg, "\n")
    os.exit(code or 1)
end

local opts, rest = getopt(arg, {
    usage = "picocom [OPTIONS] [/dev/ttyS2] [BAUD]",
    desc = "Serial terminal for the board UART. Exit: Ctrl-A Ctrl-X (or ^C); Ctrl-A Ctrl-A sends Ctrl-A.",
    {"b", "baud", "baud rate (115200)", arg = "BAUD"},
    {"e", "echo", "local echo"},
    {"c", "enter", "what Enter sends: cr (default), lf, crlf", arg = "MODE"},
    {nil, "rx", "RX pin instead of the board default", arg = "PIN"},
    {nil, "tx", "TX pin instead of the board default", arg = "PIN"},
    max = 2,
})

local baud = tonumber(opts.baud or "") or 115200
for _i, a in ipairs(rest) do
    if tonumber(a) then
        baud = tonumber(a)
    elseif a ~= "/dev/ttyS2" then
        die(a .. ": no such device (only /dev/ttyS2)", 2)
    end
end
local enter = ({cr = "\r", lf = "\n", crlf = "\r\n"})[opts.enter or "cr"] or die("-c: cr, lf or crlf", 2)
local rx, tx = tonumber(opts.rx or ""), tonumber(opts.tx or "")
if (rx == nil) ~= (tx == nil) then die("--rx and --tx go together", 2) end
if not rx and not serial.supported then die("this board has no UART pins (pass --rx PIN --tx PIN)") end
if not term.available then die("needs a terminal") end

local ok, err = pcall(serial.begin, math.tointeger(baud) or 115200, nil, rx, tx)
if not ok then die(tostring(err):gsub("^[^:]*:%d+: ", "")) end

io.write(string.format("picocom: /dev/ttyS2 %d baud. Exit: Ctrl-A Ctrl-X\r\n", baud))

-- Клавіша term.getkey -> байти для порту
local SEQ = {
    enter = enter, backspace = "\127", tab = "\t", esc = "\27", up = "\27[A", down = "\27[B", right = "\27[C",
    left = "\27[D", home = "\27[H", ["end"] = "\27[F", pgup = "\27[5~", pgdn = "\27[6~", insert = "\27[2~",
    delete = "\27[3~",
}
local function bytes(k)
    if SEQ[k] then return SEQ[k] end
    local c = k:match("^ctrl%+(%a)$")
    if c then return string.char(c:lower():byte() - 96) end
    local a = k:match("^alt%+(.)$")
    if a then return "\27" .. a end
    local f = k:match("^f(%d+)$")
    if f then
        local n = tonumber(f)
        return n <= 4 and ("\27O" .. string.char(79 + n)) or string.format("\27[%d~", ({15, 17, 18, 19, 20, 21, 23, 24})[n - 4] or 24)
    end
    if k == "resize" then return "" end
    return k -- звичайний символ (UTF-8)
end

local escape = false
while true do
    local n = serial.available()
    if n > 0 then io.write(serial.read(math.min(n, 512))) end
    local k = term.getkey(n > 0 and 0 or 10)
    if k then
        if escape then
            escape = false
            if k == "ctrl+x" or k == "ctrl+q" then break end
            if k == "ctrl+a" then serial.write("\1") end
        elseif k == "ctrl+a" then
            escape = true
        else
            local b = bytes(k)
            serial.write(b)
            if opts.echo then io.write((b:gsub("\r", "\r\n"))) end
        end
    end
end
serial["end"]()
io.write("\r\npicocom: closed\r\n")
