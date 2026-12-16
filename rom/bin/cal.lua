-- @name    cal
-- @desc    Show a calendar
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin). Тиждень — з понеділка (-s — з неділі); сьогодні — інверсією (лише на терміналі).
local getopt = require("getopt")
local opts, a = getopt(arg, {
    usage = "cal [-3] [-y] [-s] [[MONTH] YEAR]",
    desc = "Calendar of a month or a year",
    {"3", "three", "previous, this and next month"},
    {"y", "year", "the whole year"},
    {"s", "sunday", "Sunday as the first day of the week"},
    max = 2,
})
local uk = nilka.lang == "uk"
local MONTHS = uk and {"Січень", "Лютий", "Березень", "Квітень", "Травень", "Червень", "Липень", "Серпень", "Вересень",
    "Жовтень", "Листопад", "Грудень"}
    or {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"}
local DAYS = uk and {"Нд", "Пн", "Вт", "Ср", "Чт", "Пт", "Сб"} or {"Su", "Mo", "Tu", "We", "Th", "Fr", "Sa"}

local function die(msg)
    io.stderr:write("cal: ", msg, "\n")
    os.exit(2)
end
local now = os.time() > 1600000000 and os.date("*t") or nil -- годинник ще не синхронізовано — року не знаємо
local year, month = tonumber(a[2] or a[1]), tonumber(a[2] and a[1])
if #a > 0 and (not year or (a[2] and not month)) then die("MONTH and YEAR are numbers") end
if #a == 0 then
    if not now then die("the clock is not set yet, give MONTH YEAR") end
    year, month = now.year, now.month
end
year, month = math.tointeger(year) or 0, month and math.tointeger(month)
if year < 1 or year > 9999 then die("YEAR: 1..9999") end
if month and (month < 1 or month > 12) then die("MONTH: 1..12") end
if not month and opts.three then die("-3 needs a month") end

local function leap(y) return y % 4 == 0 and (y % 100 ~= 0 or y % 400 == 0) end
local function days(m, y) return m == 2 and (leap(y) and 29 or 28) or (m == 4 or m == 6 or m == 9 or m == 11) and 30 or 31 end
local function weekday(d, m, y) -- 0 — неділя (Сакамото)
    local t = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4}
    if m < 3 then y = y - 1 end
    return (y + y // 4 - y // 100 + y // 400 + t[m] + d) % 7
end
local tty = term.isatty()
local first = opts.sunday and 0 or 1

-- Місяць — 8 рядків завширшки 20
local function block(m, y, withYear)
    local title = MONTHS[m] .. (withYear and " " .. y or "")
    local w = utf8.len(title)
    local out = {string.rep(" ", (20 - w) // 2) .. title .. string.rep(" ", 20 - w - (20 - w) // 2)}
    local head = {}
    for i = 0, 6 do head[#head + 1] = DAYS[(first + i) % 7 + 1] end
    out[2] = table.concat(head, " ")
    local cell = {}
    for _i = 1, (weekday(1, m, y) - first) % 7 do cell[#cell + 1] = "  " end
    for d = 1, days(m, y) do
        local s = string.format("%2d", d)
        if tty and now and now.year == y and now.month == m and now.day == d then s = "\27[7m" .. s .. "\27[0m" end
        cell[#cell + 1] = s
    end
    while #cell < 42 do cell[#cell + 1] = "  " end
    for r = 0, 5 do out[r + 3] = table.concat(cell, " ", r * 7 + 1, r * 7 + 7) end
    return out
end
local function row(list)
    for i = 1, 8 do
        local t = {}
        for k, b in ipairs(list) do t[k] = b[i] end
        local s = table.concat(t, "  "):gsub("%s+$", "")
        if i < 8 or s ~= "" then print(s) end
    end
end
local function shift(m, y, n)
    local i = y * 12 + m - 1 + n
    return i % 12 + 1, i // 12
end

if opts.year or not month then
    local cols = 3
    if tty then
        local w = term.size()
        if w and w < 64 then cols = w < 42 and 1 or 2 end
    end
    local total = cols * 22 - 2
    print(string.rep(" ", (total - #tostring(year)) // 2) .. year)
    for m = 1, 12, cols do
        local list = {}
        for k = m, math.min(12, m + cols - 1) do list[#list + 1] = block(k, year) end
        row(list)
    end
elseif opts.three then
    local list = {}
    for n = -1, 1 do
        local m, y = shift(month, year, n)
        list[#list + 1] = block(m, y, true)
    end
    row(list)
else
    row({block(month, year, true)})
end
