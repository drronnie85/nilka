-- @name    Клімат
-- @desc    Кондиціонери Home Assistant через MQTT
-- @author  nilka
-- @version 1.1
-- @icon    icon.png
-- @config  host text     "Брокер"     maxlen=64 help="Адреса MQTT-брокера, напр. homeassistant.local або 192.168.1.10"
-- @config  port number   "Порт"       default=1883 min=1 max=65535
-- @config  user text     "Користувач" maxlen=64 help="Логін MQTT (у HA — користувач Mosquitto)"
-- @config  pass password "Пароль"     maxlen=64

-- Клімат: кондиціонери Home Assistant через MQTT.
-- У HA потрібна автоматизація-міст з ha_automation.yaml (поруч): вона публікує стан у nilka/climate/<id>/state
-- і виконує команди з nilka/climate/<id>/set/<attr>.
--
-- Knob: енкодер — змінити вибране (температура / режим / вентилятор / кімната); тап по елементу — вибрати його,
--       тап по кнопці живлення — увімк./вимк.; свайп вліво/вправо — інша кімната; довгий тап — меню.
-- Лілка: ↑↓ — вибрати елемент, ←→ — змінити, A — увімк./вимк., Start — меню.
-- Налаштування брокера — @config вище (Files -> деталі скрипта -> Налаштування, або з меню застосунку).

nilka.fps = 15
nilka.fullscreen = true -- дуга по краю кола; статусбар заважав би

local PREFIX = "nilka/climate/"
local STATE_PATTERN = "^nilka/climate/([^/]+)/state$"
local SEND_DELAY = 700 -- мс тиші перед надсиланням (кожна команда — ІЧ-сигнал кондиціонеру)
local HOLD = 4000 -- мс після зміни, поки вхідний стан не перезаписує нашого значення

state = state or {} -- остання кімната
local cfg = config -- @config: host, port, user, pass

local MODE_NAMES = {
    auto = "Авто", cool = "Холод", heat = "Тепло", dry = "Осушення",
    fan_only = "Вентилятор", heat_cool = "Тепло/холод", off = "Вимкнено",
}
local FAN_NAMES = { auto = "Авто", low = "Низька", mid = "Середня", medium = "Середня", high = "Висока" }
local MODE_COLORS = {
    auto = 0x3DCC7A, cool = 0x2E9BFF, heat = 0xFF8A2E, dry = 0x2EC9C9,
    fan_only = 0x7F93A8, heat_cool = 0xC77DFF,
}
local FIELDS = { "room", "temp", "mode", "fan", "power" }
local POWER = "\u{F011}"
local LEFT, RIGHT = "\u{F053}", "\u{F054}"

local W, H, CX, CY, R
local client, lastTry, status = nil, -100000, "Підключення до MQTT…"
local rooms, order, cur = {}, {}, 1
local focus = "temp"
local pending, hold = {}, {}
local zones = {}

-- ---------------------------------------------------------------- дані

local function split(s)
    local r = {}
    for x in (s or ""):gmatch("[^,]+") do
        if x ~= "off" then r[#r + 1] = x end
    end
    return r
end

local function parse(p)
    local t = {}
    for line in (p .. "\n"):gmatch("(.-)\r?\n") do
        local k, v = line:match("^(%w+)=(.*)$")
        if k then t[k] = v end
    end
    return t
end

local function room()
    return rooms[order[cur]]
end

local function held(id, attr)
    return (hold[id .. "/" .. attr] or 0) > sys.millis()
end

local function sortRooms()
    order = {}
    for id in pairs(rooms) do order[#order + 1] = id end
    table.sort(order, function(a, b) return rooms[a].name < rooms[b].name end)
    cur = 1
    for i, id in ipairs(order) do
        if id == state.room then cur = i end
    end
end

local function onState(id, payload)
    local t = parse(payload)
    local r = rooms[id]
    local isNew = r == nil
    r = r or { id = id }
    rooms[id] = r
    r.name = (t.name and t.name ~= "None") and t.name or id
    if not held(id, "state") then
        r.state = t.state or "off"
    end
    if t.last and t.last ~= "None" and t.last ~= "off" and not held(id, "state") then r.last = t.last end
    if not held(id, "target") then r.target = tonumber(t.target) end
    r.current = tonumber(t.current)
    r.humidity = tonumber(t.humidity)
    if not held(id, "fan") then r.fan = t.fan end
    r.fans = split(t.fans)
    r.modes = split(t.modes)
    r.min = tonumber(t.min) or 16
    r.max = tonumber(t.max) or 30
    r.step = tonumber(t.step) or 1
    if r.state ~= "off" and r.state ~= "unavailable" then
        r.last = r.state
        r.picked = nil
    end
    r.last = r.last or r.modes[1]
    if isNew then sortRooms() end
end

-- ---------------------------------------------------------------- MQTT

local function disconnect()
    if client then mqtt.disconnect(client) end
    client = nil
end

local function connect()
    if not cfg.host or cfg.host == "" then
        status = "Налаштуйте брокер (довгий тап)"
        return
    end
    status = "Підключення до " .. cfg.host .. "…"
    local c, err = mqtt.connect {
        host = cfg.host, port = cfg.port or 1883,
        client_id = "nilka-climate-" .. sys.millis(),
        username = cfg.user ~= "" and cfg.user or nil,
        password = cfg.pass ~= "" and cfg.pass or nil,
        keepalive = 30,
    }
    if not c then
        status = wifi.state() ~= "connected" and "Немає WiFi" or ("MQTT: " .. tostring(err))
        return
    end
    client = c
    mqtt.subscribe(client, PREFIX .. "+/state")
    mqtt.publish(client, PREFIX .. "refresh", "1")
    status = "Чекаю стан від Home Assistant…"
end

local function send(id, attr, value)
    if client and mqtt.connected(client) then
        mqtt.publish(client, PREFIX .. id .. "/set/" .. attr, tostring(value))
    end
end

-- Відкласти команду (кілька кроків енкодера — одна команда)
local function queue(id, attr, value, local_attr)
    pending[id .. "/" .. attr] = { id = id, attr = attr, value = value, t = sys.millis() }
    hold[id .. "/" .. local_attr] = sys.millis() + SEND_DELAY + HOLD
end

local function flush(force)
    local now = sys.millis()
    for k, p in pairs(pending) do
        if force or now - p.t >= SEND_DELAY then
            send(p.id, p.attr, p.value)
            pending[k] = nil
        end
    end
end

local function poll()
    if client and not mqtt.connected(client) then
        disconnect()
        status = "Зв'язок з MQTT втрачено"
    end
    if not client then
        if sys.millis() - lastTry > 5000 then
            lastTry = sys.millis()
            connect()
        end
        return
    end
    while true do
        local m = mqtt.receive(client)
        if not m then break end
        local id = m.topic:match(STATE_PATTERN)
        if id and m.payload ~= "" then onState(id, m.payload) end
    end
end

-- ---------------------------------------------------------------- дії

local function cycle(list, value, d)
    if #list == 0 then return value end
    local i = 1
    for k, v in ipairs(list) do
        if v == value then i = k end
    end
    return list[(i - 1 + d) % #list + 1]
end

local function change(d)
    if focus == "room" then
        if #order > 0 then
            flush(true)
            cur = (cur - 1 + d) % #order + 1
            state.room = order[cur]
        end
        return
    end
    local r = room()
    if not r then return end
    if focus == "temp" and r.target then
        local t = math.max(r.min, math.min(r.max, r.target + d * r.step))
        if t ~= r.target then
            r.target = t
            queue(r.id, "temperature", t, "target")
        end
    elseif focus == "mode" then
        if r.state ~= "off" then
            r.last = cycle(r.modes, r.last, d)
            r.state = r.last
            queue(r.id, "hvac_mode", r.last, "state")
        else -- вимкнено: режим запам'ятовуємо (вхідний стан його не чіпає), надішлемо при ввімкненні
            r.picked = cycle(r.modes, r.picked or r.last, d)
        end
    elseif focus == "fan" then
        r.fan = cycle(r.fans, r.fan, d)
        queue(r.id, "fan_mode", r.fan, "fan")
    end
end

local function togglePower()
    local r = room()
    if not r then return end
    if r.state == "off" then
        r.state = r.picked or r.last or r.modes[1] or "auto"
        r.last, r.picked = r.state, nil
    else
        r.state = "off"
    end
    pending[r.id .. "/hvac_mode"] = nil
    hold[r.id .. "/state"] = sys.millis() + HOLD
    send(r.id, "hvac_mode", r.state)
    if vibro.available then vibro.pulse(30) end
end

local function moveFocus(d)
    local i = 1
    for k, f in ipairs(FIELDS) do
        if f == focus then i = k end
    end
    focus = FIELDS[(i - 1 + d) % #FIELDS + 1]
end

local function setupBroker()
    if not ui.config() then return end -- нічого не змінили
    disconnect()
    rooms, order, cur = {}, {}, 1
    lastTry = -100000
end

local function settings()
    flush(true)
    local i = ui.menu("Клімат", { "Брокер MQTT", "Оновити стан" })
    if i == 1 then
        setupBroker()
    elseif i == 2 and client then
        mqtt.publish(client, PREFIX .. "refresh", "1")
    end
end

local function hit(x, y)
    for _, z in ipairs(zones) do
        if x >= z.x and x < z.x + z.w and y >= z.y and y < z.y + z.h then return z.name end
    end
    return "temp"
end

-- ---------------------------------------------------------------- цикл

function nilka.init()
    W, H = display.width, display.height
    CX, CY = W // 2, H // 2
    R = math.min(W, H) // 2
    if cfg.host == "" then setupBroker() end
end

function nilka.update(dt)
    poll()
    flush(false)
    local s = controller.get_state()
    if s.menu then settings() return end
    if s.swipe == "left" or s.swipe == "right" then
        local f = focus
        focus = "room"
        change(s.swipe == "left" and 1 or -1)
        focus = f
    elseif s.gesture == "tap" and s.touch then
        local z = hit(s.touch.x, s.touch.y)
        if z == "power" then togglePower() else focus = z end
    end
    local d = s.rotate or 0
    if s.left.just_pressed then d = d - 1 end
    if s.right.just_pressed then d = d + 1 end
    if s.up.just_pressed then moveFocus(-1) end
    if s.down.just_pressed then moveFocus(1) end
    if d ~= 0 then change(d) end
    if s.a.just_pressed then togglePower() end
end

local function chipSize(text, size)
    local tw, th = display.text_size(text, size)
    return tw + (size >= 20 and 24 or 18), th + (size >= 20 and 10 or 8)
end

local function chip(name, text, x, y, color, active, size)
    local w, h = chipSize(text, size)
    local fx = x - w // 2
    display.fill_rect(fx, y, w, h, 0x1C2630, h // 2)
    if active then display.rect(fx, y, w, h, color, h // 2) end
    display.text(text, x, y + (h - select(2, display.text_size(text, size))) // 2, active and 0xFFFFFF or 0xC8D0D8, size, "center")
    zones[#zones + 1] = { name = name, x = fx - 4, y = y - 4, w = w + 8, h = h + 8 }
    return h
end

-- Розкладка: круглий — дуга по краю, кнопка живлення в її розриві; прямокутний — смуга температури
local function layout()
    if display.round then
        return {
            title = CY - R * 62 // 100, temp = CY - R * 36 // 100, chips = CY + R * 22 // 100,
            power = CY + R * 70 // 100, pr = 22, chip = 20, maxw = 2 * (R - 30),
        }
    end
    return { title = 6, temp = 34, bar = 124, chips = 142, power = H - 24, pr = 18, chip = 20, maxw = W - 16 }
end

function nilka.draw()
    display.clear(0x0A0E14)
    zones = {}
    local L = layout()
    local r = room()
    if not r then
        display.text("Клімат", CX, CY - 50, 0xFFFFFF, 28, "center")
        display.text(status, CX, CY, 0xB0B8C0, 14, "center")
        if not client then
            local hint = display.round and "Довгий тап — налаштування" or "Start — налаштування"
            display.text(hint, CX, CY + 24, 0x707880, 14, "center")
        end
        return
    end
    local on = r.state ~= "off" and r.state ~= "unavailable"
    local mode = on and r.state or (r.picked or r.last)
    local col = on and (MODE_COLORS[mode] or 0x2E9BFF) or 0x55606A
    local f = r.target and math.max(0, math.min(1, (r.target - r.min) / math.max(1, r.max - r.min))) or 0

    if display.round then
        -- Дуга цільової температури: 135°..45° (розрив унизу — там кнопка живлення)
        local ar = R - 10
        display.arc(CX, CY, ar, 135, 45, 0x222C36, 10, 255, true)
        if r.target then
            if f > 0 then display.arc(CX, CY, ar, 135, (135 + 270 * f) % 360, col, 10, 255, true) end
            local a = math.rad(135 + 270 * f)
            display.fill_circle(CX + math.cos(a) * (ar - 5), CY + math.sin(a) * (ar - 5), 9, 0xFFFFFF)
        end
    elseif r.target then
        local x1, x2 = 20, W - 20
        display.fill_rect(x1, L.bar, x2 - x1, 6, 0x222C36, 3)
        local x = x1 + (x2 - x1) * f
        if f > 0 then display.fill_rect(x1, L.bar, x - x1, 6, col, 3) end
        display.fill_circle(x, L.bar + 3, 7, 0xFFFFFF)
    end

    -- Кімната
    local nameCol = focus == "room" and 0xFFFFFF or 0xC8D0D8
    display.text(r.name, CX, L.title, nameCol, 20, "center")
    local nw = display.text_size(r.name, 20)
    if #order > 1 then
        local ac = focus == "room" and col or 0x55606A
        display.text(LEFT, CX - nw // 2 - 14, L.title + 3, ac, 14, "center")
        display.text(RIGHT, CX + nw // 2 + 14, L.title + 3, ac, 14, "center")
    end
    zones[#zones + 1] = { name = "room", x = CX - nw // 2 - 30, y = L.title - 6, w = nw + 60, h = 34 }

    -- Цільова температура
    local tt = r.target and (string.format("%g", r.target) .. "°") or "--"
    local tw, th = display.text_size(tt, 48)
    if focus == "temp" then
        display.fill_rect(CX - tw // 2 - 14, L.temp - 6, tw + 28, th + 12, col, 14, 60)
    end
    display.text(tt, CX, L.temp, on and 0xFFFFFF or 0x8890A0, 48, "center")

    -- Зараз
    local now = r.current and string.format("%.1f°", r.current) or "--"
    if r.humidity then now = now .. string.format("  ·  %d%%", math.floor(r.humidity + 0.5)) end
    display.text("Зараз " .. now, CX, L.temp + th + 8, 0x9AA4AE, 14, "center")

    -- Режим і вентилятор: у ряд, якщо влазять (інакше дрібніше / одне під одним)
    local mtext = MODE_NAMES[mode] or mode or "?"
    local ftext = "Вент. " .. (FAN_NAMES[r.fan] or r.fan or "?")
    local size, gap = L.chip, 10
    local mw, fw = chipSize(mtext, size), chipSize(ftext, size)
    if mw + fw + gap > L.maxw then
        size = 14
        mw, fw = chipSize(mtext, size), chipSize(ftext, size)
    end
    if mw + fw + gap <= L.maxw then
        local total = mw + fw + gap
        chip("mode", mtext, CX - total // 2 + mw // 2, L.chips, col, focus == "mode", size)
        chip("fan", ftext, CX + total // 2 - fw // 2, L.chips, col, focus == "fan", size)
    else
        local h = chip("mode", mtext, CX, L.chips - 18, col, focus == "mode", size)
        chip("fan", ftext, CX, L.chips - 18 + h + 6, col, focus == "fan", size)
    end

    -- Живлення
    local pr = L.pr
    display.fill_circle(CX, L.power, pr, on and col or 0x2A333C)
    if focus == "power" then display.circle(CX, L.power, pr + 4, 0xFFFFFF) end
    display.text(POWER, CX, L.power - 10, 0xFFFFFF, 20, "center")
    zones[#zones + 1] = { name = "power", x = CX - pr - 6, y = L.power - pr - 6, w = 2 * pr + 12, h = 2 * pr + 12 }

    if not client then
        local sy = display.round and L.power + pr + 4 or L.chips + 34
        display.text(status, CX, sy, 0xFF8A2E, 14, "center")
    end
end
