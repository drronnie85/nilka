-- @name    Tracker
-- @desc    Мапа OSM з координатами GPS-модуля (NMEA через UART); тайли кешуються
-- @author  Андрій Ситников (drronnie85)
-- @version 1.1
-- @icon    gps
-- @config  baud select "Швидкість GPS" default=9600 options=4800,9600,19200,38400,57600,115200 unit=бод help="Швидкість UART модуля GPS (BN-220 — 9600)"
-- @config  tiles text "Сервер тайлів" default=https://a.tile.openstreetmap.org/%s.png help="URL тайла; %s — z/x/y"
--[[
    Керування:
        Стрілки - переміщення
        C, D    - маштабування
        B       - вихід
        Start   - перейти на координати з GPS (при наявності)
    Стан (координати, масштаб) — state, тайли — fs.data_dir()/tiles (/home/appdata/flash/lua/tracker/...)
--]]

lilka.show_fps = true
lilka.show_ram = true
nilka.fullscreen = true -- без статусбару (до першого display.*: розміри екрана читає modules/tracker)

-- Імена модулів — як файли (LittleFS розрізняє регістр)
GPS = require("libs.gps")
Tracker = require("modules.tracker")

tracker = nil

function lilka.init()
    state = state or {
        latitude = 50.44953,
        longitude = 30.52537,
        zoom = 13,
    }
    
    tracker = Tracker:new({
        gps = GPS:new(),
        zoom = state.zoom,
        latitude = state.latitude,
        longitude = state.longitude,
        inited = state.latitude ~= nil and state.longitude ~= nil
    })
end

function lilka.update(delta)
    tracker:update(delta)
    
    state.latitude = tracker.latitude
    state.longitude = tracker.longitude
    state.zoom = tracker.zoom

    if controller.get_state().b.pressed then
        util.exit()
    end
end

function lilka.draw()
    tracker:draw()
end