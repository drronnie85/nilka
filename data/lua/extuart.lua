-- @name    UART модуля
-- @desc    Тест UART через ext: шле рядки в порт модуля, показує прийняте
-- @author  nilka
-- @version 1.0
-- @icon    usb
-- @config  port number "Порт"  default=0 min=0 max=2 help="UART модуля (C3: 0 або 1)"
-- @config  tx   number "TX"    default=21 min=0 max=48 help="Пін передачі (C3 SuperMini: TX = GPIO21)"
-- @config  rx   number "RX"    default=20 min=0 max=48 help="Пін прийому (C3 SuperMini: RX = GPIO20). Перемичка TX-RX — луна"
-- @config  baud select "Швидкість" default=115200 options=9600,19200,38400,57600,115200,230400,460800
-- @config  every number "Кожні" default=1000 min=100 max=10000 step=100 unit="мс"

-- Що Knob шле, видно в моніторі модуля (USB C3: pio device monitor), рядки "uart0 > ...";
-- прийняте з піна RX — "uart0 < ..." там же і тут на екрані.
-- Тап / A — надіслати "tap"; енкодер / стрілки — рядок з лічильником; утримання / Start — бінарні байти 00..0F.

nilka.need_gui() -- графічний: з оболонки — помилка
local cfg = config or {}
local PORT = tonumber(cfg.port) or 0
local TX = tonumber(cfg.tx) or 21
local RX = tonumber(cfg.rx) or 20
local BAUD = tonumber(cfg.baud) or 115200
local EVERY = tonumber(cfg.every) or 1000

local W, H, CX, CY
local opened = false
local n = 0
local timer = 0
local sent, recv = 0, 0
local log = {} -- {dir, text}
local rxline = ""

local function add(dir, text)
    table.insert(log, {dir, text})
    while #log > 7 do table.remove(log, 1) end
end

local function show(s) -- непридатні символи — \xNN
    return (s:gsub("[%c\128-\255]", function(c)
        if c == "\n" then return "" end
        return string.format("\\x%02X", c:byte())
    end))
end

local function open()
    opened = ext.uart_begin(PORT, RX, TX, BAUD)
    if opened then
        add("*", string.format("uart%d tx%d rx%d %d", PORT, TX, RX, BAUD))
    else
        add("!", ext.error())
    end
end

local function send(s)
    if not opened then return end
    local k = ext.uart_write(PORT, s)
    sent = sent + k
    add(">", show(s))
end

function nilka.init()
    W, H = display.width, display.height
    CX, CY = W // 2, H // 2
    if ext.wait(5) then open() end
end

function nilka.update(dt)
    if not ext.ready() then
        opened = false -- після повернення модуля налаштування повторить ядро, але пін міг змінитися — відкриємо знову
    elseif not opened then
        open()
    end

    if opened then
        timer = timer + dt * 1000
        if timer >= EVERY then
            timer = 0
            n = n + 1
            send(string.format("nilka #%d t=%.1f\n", n, sys.millis() / 1000))
        end
        local avail = ext.uart_available(PORT)
        if avail > 0 then
            local data = ext.uart_read(PORT, avail)
            recv = recv + #data
            rxline = rxline .. data
            while true do
                local i = rxline:find("\n", 1, true)
                if not i then break end
                add("<", show(rxline:sub(1, i)))
                rxline = rxline:sub(i + 1)
            end
            if #rxline > 40 then add("<", show(rxline)); rxline = "" end
        end
    end

    local s = controller.get_state()
    if s.activate then
        send("tap\n")
    elseif s.menu then
        local b = {}
        for i = 0, 15 do b[#b + 1] = string.char(i) end
        send(table.concat(b))
    elseif (s.rotate or 0) ~= 0 then
        n = n + 1
        send(string.format("rotate %d #%d\n", s.rotate, n))
    end
end

function nilka.draw()
    display.clear(0x101418)
    local top = display.round and 70 or 8
    display.text("UART модуля", CX, top, 0xFFFFFF, 20, "center")
    local st
    if not ext.ready() then
        st = "модуль: " .. ext.state()
    else
        st = string.format("> %d B   < %d B", sent, recv)
    end
    display.text(st, CX, top + 28, ext.ready() and 0x9AA4AE or 0xFF8A2E, 14, "center")
    local y = top + 56
    local left = display.round and 50 or 10
    for _, e in ipairs(log) do
        local col = e[1] == ">" and 0x3C8CFF or e[1] == "<" and 0x40D060 or e[1] == "!" and 0xFF5050 or 0x707880
        display.text(e[1] .. " " .. e[2], left, y, col, 14)
        y = y + 20
    end
    local hy = H - (display.round and 78 or 40)
    display.text("тап — tap, енкодер — рядок", CX, hy, 0x5A646E, 14, "center")
    display.text("утримання — байти 00..0F", CX, hy + 18, 0x5A646E, 14, "center")
end
