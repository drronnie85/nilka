-- @name    Кратери
-- @desc    Карта OSM, тап — вибух, а на місці лишається кратер назавжди
-- @author  nilka
-- @version 1.0
-- @icon    icon.png
-- @config  radius number "Розмір вибуху" default=28 min=8 max=90 step=2 unit=px help="Радіус кратера на екрані в момент вибуху (віддаль — менший, ближче — більший)"
-- @config  sound  bool   "Звук"          default=true
-- @config  vibro  bool   "Вібро"         default=true

-- Кратери: гібрид GPS-трекера й Asteroids. Карта OpenStreetMap крутиться як у трекері, тап — вибух
-- (спалах, вогняна куля, уламки, ударна хвиля, дим), а на мапі назавжди лишається чорна воронка.
-- Воронки зберігаються в state (широта, довгота, радіус у метрах), тож масштабуються разом з картою.
--
-- Knob:  палець — тягнути карту, тап — вибух, енкодер — масштаб, довгий тап — меню, свайп згори — вихід.
-- Лілка: стрілки — рух, C/D — масштаб, A — вибух у приціл, Start — меню, B — вихід.

nilka.fps = 30
nilka.fullscreen = true
nilka.capture_back = true -- C/D — масштаб (а не «додому»/«налаштування»), вихід — сам

local TILE = 256
local TILES_DIR = fs.data_dir() .. "/tiles" -- кеш тайлів OSM: /home/appdata/<шлях>/craters/data/tiles
local TILE_URL = "https://a.tile.openstreetmap.org/%s.png"
local RETRY_AFTER = 10 -- с
local ZOOM_MIN, ZOOM_MAX = 3, 19
local MOVE_SPEED = 260 -- px/с стрілками
local BOOM_TIME = 1.6 -- с — тривалість вибуху

local W, H = display.width, display.height
local CX, CY = W / 2, H / 2
local ROUND = display.round
local caps = controller.caps()

local BLACK = 0x000000
local WHITE = 0xFFFFFF
local YELLOW = 0xFFE14A
local ORANGE = 0xFF7A1A
local RED = 0xD8261C
local GRAY = 0x6A6A6A

local cfg = config or {}
local RADIUS = tonumber(cfg.radius) or 28

-- ---------------------------------------------------------------- стан

state = state or {}
state.lat = state.lat or 55.752004
state.lon = state.lon or 37.617734
state.zoom = state.zoom or 15
state.craters = state.craters or {} -- {lat, lon, r = метри}

-- ---------------------------------------------------------------- проєкція (Web Mercator)

local function worldSize(z)
    return TILE * 2 ^ z
end

local function toPixel(lat, lon, z)
    local s = worldSize(z)
    local r = math.rad(math.max(-85.05, math.min(85.05, lat)))
    local x = (lon + 180) / 360 * s
    local y = (1 - math.log(math.tan(r) + 1 / math.cos(r)) / math.pi) / 2 * s
    return x, y
end

local function toLatLon(x, y, z)
    local s = worldSize(z)
    local lon = x / s * 360 - 180
    local e = math.exp(math.pi * (1 - 2 * y / s)) -- sinh(v) = (e^v - e^-v) / 2 (у Lua 5.4 math.sinh немає)
    local lat = math.deg(math.atan((e - 1 / e) / 2))
    return lat, lon
end

-- метрів на піксель на цій широті й масштабі
local function metersPerPx(lat, z)
    return 156543.03392 * math.cos(math.rad(lat)) / 2 ^ z
end

-- центр карти — у глобальних пікселях поточного масштабу
local camX, camY = toPixel(state.lat, state.lon, state.zoom)

local function syncState()
    state.lat, state.lon = toLatLon(camX, camY, state.zoom)
end

local function screenToPixel(sx, sy)
    return camX + (sx - CX), camY + (sy - CY)
end

local function geoToScreen(lat, lon)
    local x, y = toPixel(lat, lon, state.zoom)
    local s = worldSize(state.zoom)
    local dx = x - camX
    -- карта по колу за довготою: найближча копія
    if dx > s / 2 then dx = dx - s elseif dx < -s / 2 then dx = dx + s end
    return CX + dx, CY + (y - camY)
end

-- ---------------------------------------------------------------- тайли

local tiles = {}    -- ключ -> img
local missing = {}  -- ключ -> true (немає файлу, чекає завантаження)
local failed = {}   -- ключ -> час невдачі
local needed = {}   -- ключ -> {x, y} (екранна позиція) для поточного кадру
local job, jobKey = nil, nil

local function tilePath(key)
    return string.format("%s/%s.png", TILES_DIR, key)
end

local function loadTile(key)
    local ok, img = pcall(image.load, tilePath(key))
    if ok and img then
        tiles[key] = img
        missing[key] = nil
        return true
    end
    missing[key] = true
    return false
end

-- Які тайли видно і де; з диска — не більше 2 за кадр (щоб тягнути карту плавно)
local function updateTiles()
    local z = state.zoom
    local n = 2 ^ z
    local left, top = camX - CX, camY - CY
    local tx0, ty0 = math.floor(left / TILE), math.floor(top / TILE)
    local tx1, ty1 = math.floor((left + W - 1) / TILE), math.floor((top + H - 1) / TILE)
    local now = {}
    for ty = ty0, ty1 do
        if ty >= 0 and ty < n then
            for tx = tx0, tx1 do
                local key = string.format("%d/%d/%d", z, tx % n, ty)
                now[key] = { math.floor(tx * TILE - left), math.floor(ty * TILE - top) }
            end
        end
    end
    needed = now
    for key, img in pairs(tiles) do
        if not now[key] then
            img:free()
            tiles[key] = nil
        end
    end
    local loads = 0
    for key in pairs(now) do
        if not tiles[key] and not missing[key] and loads < 2 then
            loadTile(key)
            loads = loads + 1
        end
    end
end

local function pendingCount()
    local c = 0
    for key in pairs(missing) do
        if needed[key] then c = c + 1 end
    end
    return c
end

-- Завантаження: по одному у фоні, найближчий до центру першим
local function downloadNext()
    if job then
        if not job:done() then return end
        local key, res = jobKey, job:result()
        job, jobKey = nil, nil
        if res and res.code == 200 and needed[key] and loadTile(key) then
            failed[key] = nil
        elseif not (res and res.code == 200) then
            failed[key] = sys.millis() / 1000
        end
    end
    if not http or not http.request then return end
    local t = sys.millis() / 1000
    local best, bestD
    for key in pairs(missing) do
        local pos = needed[key]
        if not pos then
            missing[key] = nil
        elseif not failed[key] or t - failed[key] > RETRY_AFTER then
            local dx, dy = pos[1] + TILE / 2 - CX, pos[2] + TILE / 2 - CY
            local d = dx * dx + dy * dy
            if not bestD or d < bestD then best, bestD = key, d end
        end
    end
    if best then
        job, jobKey = http.request({ url = string.format(TILE_URL, best), file = tilePath(best) }), best
    end
end

-- ---------------------------------------------------------------- звук

local boomSound
if audio and audio.available and cfg.sound ~= false then
    for _, p in ipairs({ "/flash/lua/asteroids/resources/boom.wav", "/sd/lua/asteroids/resources/boom.wav" }) do
        if fs.exists(p) then
            boomSound = audio.load(p)
            if boomSound then break end
        end
    end
end

local function playBoom()
    if cfg.sound ~= false then
        if boomSound then
            audio.play(boomSound)
        elseif audio and audio.available then
            audio.tone(70, 450, "noise", 90)
        elseif buzzer and buzzer.available then
            buzzer.play_melody({ { 120, 16 }, { 90, 16 }, { 60, 8 } }, 600)
        end
    end
    if cfg.vibro ~= false and vibro and vibro.available then
        vibro.pulse(260, 255)
    end
end

-- ---------------------------------------------------------------- вибухи

local booms = {} -- {lat, lon, t, r, debris = {...}, sparks = {...}, smoke = {...}}
local shake = 0

local function rnd(a, b)
    return a + math.random() * (b - a)
end

-- уламок — ламаний відрізок як у векторних Asteroids
local function newDebris(r)
    local a = rnd(0, 2 * math.pi)
    local v = rnd(r * 4, r * 9)
    local pts = {}
    local k = math.random(3, 4)
    local size = rnd(r * 0.18, r * 0.4)
    for i = 1, k do
        local pa = (i - 1) / k * 2 * math.pi + rnd(-0.4, 0.4)
        pts[#pts + 1] = { math.cos(pa) * size * rnd(0.5, 1), math.sin(pa) * size * rnd(0.5, 1) }
    end
    return { x = 0, y = 0, vx = math.cos(a) * v, vy = math.sin(a) * v, rot = rnd(0, 6.28), vr = rnd(-9, 9), pts = pts }
end

local function explode(sx, sy)
    local px, py = screenToPixel(sx, sy)
    local lat, lon = toLatLon(px % worldSize(state.zoom), py, state.zoom)
    local r = RADIUS
    local b = { lat = lat, lon = lon, t = 0, r = r, debris = {}, sparks = {}, smoke = {} }
    for i = 1, 14 do b.debris[i] = newDebris(r) end
    for i = 1, 48 do
        local a, v = rnd(0, 2 * math.pi), rnd(r * 5, r * 16)
        b.sparks[i] = { x = 0, y = 0, vx = math.cos(a) * v, vy = math.sin(a) * v, life = rnd(0.25, 0.7) }
    end
    for i = 1, 7 do
        local a, d = rnd(0, 2 * math.pi), rnd(0, r * 0.6)
        b.smoke[i] = { x = math.cos(a) * d, y = math.sin(a) * d, vx = math.cos(a) * rnd(4, 14), vy = math.sin(a) * rnd(4, 14) - 6,
            r = rnd(r * 0.35, r * 0.6), delay = rnd(0.25, 0.5) }
    end
    booms[#booms + 1] = b
    -- воронка — одразу в стан (у метрах, щоб масштабувалась з картою); вогонь її спершу закриває
    table.insert(state.craters, { lat = lat, lon = lon, r = r * metersPerPx(lat, state.zoom) })
    state.save()
    shake = 0.35
    playBoom()
end

local function updateBooms(dt)
    for i = #booms, 1, -1 do
        local b = booms[i]
        b.t = b.t + dt
        local drag = math.exp(-3.2 * dt)
        for _, d in ipairs(b.debris) do
            d.x, d.y = d.x + d.vx * dt, d.y + d.vy * dt
            d.vx, d.vy = d.vx * drag, d.vy * drag
            d.rot = d.rot + d.vr * dt
        end
        local sdrag = math.exp(-4.5 * dt)
        for _, s in ipairs(b.sparks) do
            s.x, s.y = s.x + s.vx * dt, s.y + s.vy * dt
            s.vx, s.vy = s.vx * sdrag, s.vy * sdrag
        end
        for _, m in ipairs(b.smoke) do
            if b.t > m.delay then
                m.x, m.y = m.x + m.vx * dt, m.y + m.vy * dt
                m.r = m.r + 10 * dt
            end
        end
        if b.t > BOOM_TIME then table.remove(booms, i) end
    end
    if shake > 0 then shake = math.max(0, shake - dt) end
end

-- колір a -> b, k 0..1
local function mix(a, b, k)
    k = math.max(0, math.min(1, k))
    local function ch(c, s) return (c >> s) & 0xFF end
    local function m(s) return math.floor(ch(a, s) + (ch(b, s) - ch(a, s)) * k + 0.5) end
    return (m(16) << 16) | (m(8) << 8) | m(0)
end

-- напівпрозоре коло (скруглений квадрат)
local function blob(x, y, r, color, opa)
    if r < 1 or opa <= 0 then return end
    display.fill_rect(x - r, y - r, 2 * r, 2 * r, color, r, math.floor(math.min(255, opa)))
end

local function easeOut(k)
    k = math.max(0, math.min(1, k))
    return 1 - (1 - k) * (1 - k)
end

local function drawBoom(b, ox, oy)
    local x, y = geoToScreen(b.lat, b.lon)
    x, y = x + ox, y + oy
    local t, r = b.t, b.r
    if x < -r * 8 or x > W + r * 8 or y < -r * 8 or y > H + r * 8 then return end

    -- дим (сірі клуби, що розходяться й тануть)
    for _, m in ipairs(b.smoke) do
        if t > m.delay then
            local k = (t - m.delay) / (BOOM_TIME - m.delay)
            blob(x + m.x, y + m.y, m.r * 1.3, mix(0x504840, 0x303030, k), 170 * (1 - k))
        end
    end

    -- ударна хвиля
    if t < 0.6 then
        local k = t / 0.6
        local rr = r * (0.8 + 3.4 * easeOut(k))
        display.arc(x, y, rr, 0, 360, mix(WHITE, ORANGE, k), math.max(2, math.floor(6 * (1 - k))), math.floor(220 * (1 - k)))
    end

    -- вогняна куля: розгортається за 0.25 с, потім тьмяніє
    if t < 1.0 then
        local grow = easeOut(t / 0.25)
        local fade = t < 0.3 and 1 or math.max(0, 1 - (t - 0.3) / 0.7)
        blob(x, y, r * (0.6 + 1.4 * grow), mix(ORANGE, RED, t / 0.8), 220 * fade)
        blob(x, y, r * (0.4 + 0.9 * grow), mix(YELLOW, ORANGE, t / 0.6), 240 * fade)
        if t < 0.45 then
            blob(x, y, r * (0.2 + 0.5 * grow), WHITE, 255 * (1 - t / 0.45))
        end
    end

    -- іскри
    for _, s in ipairs(b.sparks) do
        if t < s.life then
            local k = t / s.life
            local c = mix(YELLOW, RED, k)
            local tx, ty = s.vx * 0.035, s.vy * 0.035 -- хвіст за швидкістю
            display.line(x + s.x, y + s.y, x + s.x - tx, y + s.y - ty, c, 2)
        end
    end

    -- уламки
    local dk = t / BOOM_TIME
    local dc = mix(0xE8E0D0, 0x403830, dk)
    for _, d in ipairs(b.debris) do
        local cs, sn = math.cos(d.rot), math.sin(d.rot)
        local n = #d.pts
        for i = 1, n do
            local p, q = d.pts[i], d.pts[i % n + 1]
            display.line(x + d.x + p[1] * cs - p[2] * sn, y + d.y + p[1] * sn + p[2] * cs,
                x + d.x + q[1] * cs - q[2] * sn, y + d.y + q[1] * sn + q[2] * cs, dc, 2)
        end
    end

    -- спалах на весь екран у першу мить
    if t < 0.1 then
        display.fill_rect(0, 0, W, H, WHITE, 0, math.floor(150 * (1 - t / 0.1)))
    end
end

-- ---------------------------------------------------------------- малювання

local function drawCraters(ox, oy)
    local mpp = metersPerPx(state.lat, state.zoom)
    for _, c in ipairs(state.craters) do
        local r = c.r / mpp
        local x, y = geoToScreen(c.lat, c.lon)
        x, y = x + ox, y + oy
        if x > -r and x < W + r and y > -r and y < H + r then
            if r < 1.5 then
                display.pixel(x, y, BLACK)
            else
                if r > 5 then -- обпалений край
                    blob(x, y, r * 1.25, 0x2A1E14, 120)
                end
                display.fill_circle(x, y, r, BLACK)
            end
        end
    end
end

local function label(text, x, y, color)
    local tw, th = display.text_size(text, 20)
    display.fill_rect(x - tw / 2 - 7, y - 2, tw + 14, th + 4, BLACK, 7, 150)
    display.text(text, x, y, color or WHITE, 20, "center")
end

local function arcLabel(text, angle, color)
    local r = W / 2 - 14
    local tw = display.text_size(text, 20)
    local span = math.deg(tw / r)
    local a0, a1 = angle - span / 2, angle + span / 2
    if a0 < 0 then a0, a1 = a0 + 360, a1 + 360 end
    display.arc(CX, CY, r + 12, a0 - 1, a1 + 1, BLACK, 24, 150, true)
    display.text_arc(text, CX, CY, r, angle, color or WHITE, 20)
end

local zoomShownAt = -10

local function drawHud()
    local count = "Кратерів: " .. #state.craters
    if ROUND then
        arcLabel(count, -90)
    else
        label(count, CX, 4)
    end
    local pending = pendingCount()
    if pending > 0 then
        local s = "Карта: " .. pending
        if ROUND then arcLabel(s, 90, YELLOW) else label(s, CX, H - 26, YELLOW) end
    end
    if sys.millis() / 1000 - zoomShownAt < 1.5 then
        label("x" .. state.zoom, ROUND and W - 44 or W - 30, CY - 12, YELLOW)
    end
    -- приціл (без тачу — вибух у центр)
    if not caps.touch then
        display.line(CX - 10, CY, CX - 3, CY, RED, 2)
        display.line(CX + 3, CY, CX + 10, CY, RED, 2)
        display.line(CX, CY - 10, CX, CY - 3, RED, 2)
        display.line(CX, CY + 3, CX, CY + 10, RED, 2)
    end
end

-- ---------------------------------------------------------------- керування

local function setZoom(z)
    z = math.max(ZOOM_MIN, math.min(ZOOM_MAX, z))
    if z == state.zoom then return end
    syncState()
    state.zoom = z
    camX, camY = toPixel(state.lat, state.lon, z)
    zoomShownAt = sys.millis() / 1000
end

local function menu()
    local items = { "Продовжити", "Скасувати останній", "Очистити карту", "Вийти" }
    local i = ui.menu("Кратери", items)
    if i == 2 and #state.craters > 0 then
        table.remove(state.craters)
        state.save()
    elseif i == 3 and #state.craters > 0 then
        if ui.ask("Очистити карту?", "Усі " .. #state.craters .. " кратерів зникнуть", false) then
            state.craters = {}
            state.save()
        end
    elseif i == 4 then
        syncState()
        os.exit()
    end
end

local lastTouch

function nilka.update(dt)
    local s = controller.get_state()
    if s.back then
        syncState()
        os.exit()
    end
    if s.menu then
        menu()
        lastTouch = nil
        return
    end

    -- масштаб: енкодер (за годинниковою — ближче), C/D на Лілці
    local dz = (s.rotate or 0)
    if s.c.just_pressed then dz = dz + 1 end
    if s.d.just_pressed then dz = dz - 1 end
    if dz ~= 0 then setZoom(state.zoom + (dz > 0 and 1 or -1)) end

    -- рух стрілками
    local mx, my = 0, 0
    if s.left.pressed then mx = mx - 1 end
    if s.right.pressed then mx = mx + 1 end
    if s.up.pressed then my = my - 1 end
    if s.down.pressed then my = my + 1 end
    camX, camY = camX + mx * MOVE_SPEED * dt, camY + my * MOVE_SPEED * dt

    -- палець тягне карту 1:1
    local t = s.touch
    if t.pressed then
        if lastTouch then
            camX = camX - (t.x - lastTouch[1])
            camY = camY - (t.y - lastTouch[2])
        end
        lastTouch = { t.x, t.y }
    else
        lastTouch = nil
    end
    local ws = worldSize(state.zoom)
    camX = camX % ws
    camY = math.max(0, math.min(ws, camY))

    -- вибух
    if s.gesture == "tap" then
        explode(t.x, t.y)
    elseif s.a.just_pressed then
        explode(CX, CY)
    end

    updateBooms(dt)
    updateTiles()
    downloadNext()
end

function nilka.draw()
    local ox, oy = 0, 0
    if shake > 0 then
        local a = shake / 0.35 * 7
        ox, oy = math.floor(rnd(-a, a)), math.floor(rnd(-a, a))
    end
    display.clear(0x10161C)
    for key, pos in pairs(needed) do
        local img = tiles[key]
        if img then
            display.image(img, pos[1] + ox, pos[2] + oy)
        else
            display.rect(pos[1] + ox, pos[2] + oy, TILE, TILE, 0x26303A)
        end
    end
    drawCraters(ox, oy)
    for _, b in ipairs(booms) do drawBoom(b, ox, oy) end
    drawHud()
end

function nilka.init()
    math.randomseed(sys.millis())
    updateTiles()
end
