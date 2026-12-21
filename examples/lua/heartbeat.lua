-- @name Heartbeat
-- @desc Приклад сервісу: раз на хвилину пише аптайм і вільну RAM у лог
-- @config interval number "Інтервал" default=60 min=5 max=3600 unit=с
--
-- Запустити як сервіс: service add /flash/lua/heartbeat.lua  (або Settings -> Застосунки -> Сервіси -> Додати)
-- Керування: service heartbeat status|stop|start|restart|log, service heartbeat disable — не запускати при старті.

service.interval = 1 -- nilka.update раз на секунду (замість nilka.fps)

local LOG = fs.data_dir() .. "/heartbeat.log" -- /home/nilka/appdata/flash/lua/heartbeat/data/heartbeat.log
local since = 0

local function log(msg)
    print(msg) -- у системний лог: "[heartbeat] ..." (service heartbeat log)
    local f = io.open(LOG, "a")
    if f then
        f:write(os.date("%Y-%m-%d %H:%M:%S "), msg, "\n")
        f:close()
    end
end

function nilka.init()
    state = state or {}
    state.starts = (state.starts or 0) + 1
    state.save()
    log(string.format("start #%d", state.starts))
end

function nilka.update(dt)
    since = since + dt
    local left = config.interval - since
    service.set_status(string.format("next in %d s, beats %d", math.max(0, math.ceil(left)), state.beats or 0))
    if left > 0 then return end
    since = 0
    state.beats = (state.beats or 0) + 1
    log(string.format("alive %d s, heap %d KB", sys.millis() // 1000, sys.info().heap_free // 1024))
end

-- service heartbeat stop: цикл завершився, прибрати за собою (state збережеться сам)
function service.on_stop()
    log("stopped")
end
