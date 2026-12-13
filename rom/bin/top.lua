-- @name    top
-- @desc    Tasks and CPU load
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin). На терміналі — оновлюється кожні -d с, q — вийти; інакше — один знімок.
local getopt = require("getopt")
local opts = getopt(arg, {
    usage = "top [-d SEC] [-n N]",
    desc = "FreeRTOS tasks sorted by CPU load",
    {"d", "delay", "refresh interval, seconds (default 2)", arg = "SEC"},
    {"n", "iterations", "number of updates", arg = "N"},
    max = 0,
})
local live = term.isatty(0) and term.isatty(1)
local delay = math.floor((tonumber(opts.delay or 2) or 2) * 1000)
local n = tonumber(opts.iterations or (live and 0 or 1)) or 1
local cores = sys.info().cores
local _cols, rows = 80, 1000
if live then _cols, rows = term.size() end

local function hms(ms)
    local s = ms // 1000
    return string.format("%02d:%02d:%02d", s // 3600, s // 60 % 60, s % 60)
end

local prev, prevTotal = {}, 0
local ts, total = sys.tasks()
if #ts == 0 then
    io.stderr:write("top: no task info here\n")
    os.exit(1)
end
for _i, t in ipairs(ts) do prev[t.name] = t.runtime end
prevTotal = total
sys.sleep(500) -- перший замір — за пів секунди

local done = 0
while true do
    ts, total = sys.tasks()
    local dt = total - prevTotal
    local sum = 0
    for _i, t in ipairs(ts) do
        local p = prev[t.name]
        t.cpu = (dt > 0 and p) and (t.runtime - p) * 100 / dt or 0
        if not t.name:find("^IDLE") then sum = sum + t.cpu end
    end
    table.sort(ts, function(x, y) return x.cpu > y.cpu end)
    local h = sys.heap()
    local out = {}
    if live then out[1] = "\27[H\27[2J" end
    out[#out + 1] = string.format("top - up %s, %d tasks, CPU %.0f%% (of %d00%%)\n", hms(sys.millis()), #ts, sum, cores)
    out[#out + 1] = string.format("RAM %d/%d KB free (min %d), PSRAM %d/%d KB free\n\n", h.ram.free // 1024,
        h.ram.total // 1024, h.ram.min // 1024, h.psram.free // 1024, h.psram.total // 1024)
    out[#out + 1] = string.format("%-16s %4s %3s %6s %7s %s\n", "NAME", "CORE", "PRI", "CPU%", "SPARE", "MEM")
    for k, t in ipairs(ts) do
        if k > rows - 7 then break end -- на терміналі — скільки влазить (найзавантаженіші зверху)
        out[#out + 1] = string.format("%-16s %4s %3d %6.1f %7d %s\n", t.name, t.core >= 0 and tostring(t.core) or "-",
            t.priority, t.cpu, t.stack_free, t.psram and "psram" or "ram")
    end
    if live then out[#out + 1] = "\nq - quit" end
    io.write(table.concat(out))
    prev = {}
    for _i, t in ipairs(ts) do prev[t.name] = t.runtime end
    prevTotal = total
    done = done + 1
    if n > 0 and done >= n then break end
    if live then
        local k = term.getkey(delay)
        if k == "q" or k == "Q" or k == "ctrl+c" then break end
    else
        sys.sleep(delay)
    end
end
if live then io.write("\n") end
