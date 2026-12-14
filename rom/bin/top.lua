-- @name    top
-- @desc    Tasks and CPU load
-- @author  nilka
-- @version 1.1

-- Команда оболонки (вбудована /rom/bin). На терміналі — оновлюється кожні -d с, q — вийти; інакше — один знімок.
local getopt = require("getopt")
local opts = getopt(arg, {
    usage = "top [-d SEC] [-n N] [-o FIELD] [-r]",
    desc = "FreeRTOS tasks sorted by CPU load (or -o FIELD: cpu name pri core stack used spare)",
    {"d", "delay", "refresh interval, seconds (default 2)", arg = "SEC"},
    {"n", "iterations", "number of updates", arg = "N"},
    {"o", "sort", "sort field: cpu name pri core stack used spare", arg = "FIELD"},
    {"r", "reverse", "reverse the sort order"},
    max = 0,
})
local live = term.isatty(0) and term.isatty(1)
local delay = math.floor((tonumber(opts.delay or 2) or 2) * 1000)
local n = tonumber(opts.iterations or (live and 0 or 1)) or 1
local cores = sys.info().cores

-- Поля сортування: напрямок за замовчуванням — «найцікавіше зверху» (spare — хто найближче до переповнення стека)
local FIELDS = {
    cpu = {desc = true}, name = {}, pri = {desc = true}, core = {}, stack = {desc = true}, used = {desc = true},
    spare = {},
}
local ORDER = {"name", "core", "pri", "cpu", "stack", "used", "spare"} -- як колонки (< > — сусіднє)
local KEYS = {P = "cpu", N = "name", M = "used", S = "spare"}
local sortBy = opts.sort or "cpu"
if not FIELDS[sortBy] then
    io.stderr:write("top: unknown sort field '" .. sortBy .. "' (cpu name pri core stack used spare)\n")
    os.exit(1)
end
local reverse = opts.reverse and true or false
local _cols, rows = 80, 1000
if live then _cols, rows = term.size() end

local function value(t, f)
    if f == "pri" then return t.priority end
    if f == "spare" then return t.stack_free end
    if f == "used" then return t.stack > 0 and t.stack - t.stack_free or -1 end
    if f == "name" then return t.name:lower() end
    return t[f]
end

local function sortTasks(ts)
    local desc = FIELDS[sortBy].desc
    if reverse then desc = not desc end
    table.sort(ts, function(x, y)
        local a, b = value(x, sortBy), value(y, sortBy)
        if a == b then return x.name < y.name end
        if desc then return a > b end
        return a < b
    end)
end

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

-- Заголовок: колонка сортування позначена * (на терміналі — ще й інверсією)
local function head(f, w, title, left)
    local s = (f == sortBy and "*" or "") .. title
    s = left and string.format("%-" .. w .. "s", s) or string.format("%" .. w .. "s", s)
    if live and f == sortBy then return "\27[7m" .. s .. "\27[0m" end
    return s
end

local function draw(ts, sum)
    sortTasks(ts)
    local h = sys.heap()
    local out = {}
    if live then out[1] = "\27[H\27[2J" end
    out[#out + 1] = string.format("top - up %s, %d tasks, CPU %.0f%% (of %d00%%)\n", hms(sys.millis()), #ts, sum, cores)
    out[#out + 1] = string.format("RAM %d/%d KB free (min %d), PSRAM %d/%d KB free\n\n", h.ram.free // 1024,
        h.ram.total // 1024, h.ram.min // 1024, h.psram.free // 1024, h.psram.total // 1024)
    out[#out + 1] = table.concat({head("name", 16, "NAME", true), head("core", 4, "CORE"), head("pri", 3, "PRI"),
        head("cpu", 6, "CPU%"), head("stack", 6, "STACK"), head("used", 6, "USED"), head("spare", 6, "SPARE"), "STK\n"}, " ")
    for k, t in ipairs(ts) do
        if k > rows - 7 then break end -- на терміналі — скільки влазить (верх списку)
        out[#out + 1] = string.format("%-16s %4s %3d %6.1f %6s %6s %6d %s\n", t.name, t.core >= 0 and tostring(t.core) or "-",
            t.priority, t.cpu, t.stack > 0 and tostring(t.stack) or "?", t.stack > 0 and tostring(t.stack - t.stack_free) or "?",
            t.stack_free, t.psram and "psram" or "ram")
    end
    if live then out[#out + 1] = "\nq quit  P cpu  M used  N name  S spare  < > column  R reverse" end
    io.write(table.concat(out))
end

-- Клавіша сортування: true — змінили (перемалювати без нового заміру)
local function sortKey(k)
    if k and KEYS[k] then
        sortBy, reverse = KEYS[k], false
    elseif k == "R" or k == "r" then
        reverse = not reverse
    elseif k == "<" or k == ">" then
        local i = 1
        for j, f in ipairs(ORDER) do if f == sortBy then i = j end end
        i = math.max(1, math.min(#ORDER, i + (k == ">" and 1 or -1)))
        sortBy, reverse = ORDER[i], false
    else
        return false
    end
    return true
end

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
    draw(ts, sum)
    prev = {}
    for _i, t in ipairs(ts) do prev[t.name] = t.runtime end
    prevTotal = total
    done = done + 1
    if n > 0 and done >= n then break end
    if live then
        local quit = false
        local deadline = sys.millis() + delay
        while true do
            local k = term.getkey(math.max(0, deadline - sys.millis()))
            if k == "q" or k == "Q" or k == "ctrl+c" then quit = true break end
            if k == nil or sys.millis() >= deadline then break end
            if sortKey(k) then draw(ts, sum) end
        end
        if quit then break end
    else
        sys.sleep(delay)
    end
end
if live then io.write("\n") end
