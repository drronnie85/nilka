-- @name    man
-- @desc    Manual pages from the nilka documentation
-- @author  nilka
-- @version 2.0

-- Команда оболонки (вбудована /rom/bin). Сторінки ставлять пакети (папка man/ архіву) у /usr/share/man/<мова>/:
--   КОМАНДА.md — розділ 1; самі команди ОС — у пакеті `man` (docs/man, збирає tools/manpkg.py)
--   lua/*.md   — розділ 3, Lua API (docs/lua); guide/*.md — розділ 7, теми й залізо (docs/shell, hardware.md)
-- Мовою системи; немає перекладу — en, далі uk.
--   man [N] NAME — без N — перший розділ, де щось є. У розділах 3 і 7: рядки таблиць, де NAME — команда чи функція,
--                  і розділи з NAME у заголовку; нема — пункти й абзаци, де згадано `NAME ...` чи NAME(
--   man -k WORD  — сторінки й функції, де трапляється WORD (як apropos)
-- У термінал — через less, якщо не влазить на екран. Коди: 0, 1 — нічого не знайдено, 2 — аргументи.
local DOC = pkg.dirs().man
local LANGS = {}
for _i, l in ipairs({ui.language(), "en", "uk"}) do
    if l ~= LANGS[1] and l ~= LANGS[2] then LANGS[#LANGS + 1] = l end
end
local SECTIONS = {[3] = "lua", [7] = "guide"}
local SAME = {["["] = "test", ["."] = "source"} -- імена, що не годяться для файлу

-- Імена сторінок у теці розділу (dir "" — команди), за всіма мовами разом
local function pagesIn(dir)
    local t, seen = {}, {}
    for _i, l in ipairs(LANGS) do
        for _j, e in ipairs(fs.list(DOC .. "/" .. l .. dir) or {}) do
            local n = e.name:match("^(.+)%.md$")
            if n and not e.dir and not seen[n] then t[#t + 1], seen[n] = n, true end
        end
    end
    table.sort(t)
    return t
end

local function usage(code)
    io.stderr:write("usage: man [1|3|7] NAME | man -k WORD\n")
    os.exit(code)
end

local tty = term.isatty(1)
local BOLD, OFF = tty and "\27[1m" or "", tty and "\27[0m" or ""

local function read(name)
    for _i, l in ipairs(LANGS) do
        local f = io.open(DOC .. "/" .. l .. "/" .. name .. ".md", "rb")
        if f then
            local s = f:read("a")
            f:close()
            return (s:gsub("\r\n", "\n"))
        end
    end
end

local function lower(s) -- ASCII: кирилицю string.lower не чіпає, але імена команд — латиницею
    return s:lower()
end

-- Markdown -> текст: `код` і **жирне** — жирним у терміналі, посилання — лише текст
local function inline(s)
    s = s:gsub("\\|", "\1")
    s = s:gsub("%[([^%]]+)%]%([^%)]*%)", "%1")
    s = s:gsub("%*%*(.-)%*%*", BOLD .. "%1" .. OFF)
    s = s:gsub("`([^`]*)`", BOLD .. "%1" .. OFF)
    return (s:gsub("\1", "|"))
end

-- Ширина без керівних послідовностей (UTF-8: рахуємо символи)
local function width(s)
    s = s:gsub("\27%[[%d;]*m", "")
    return utf8.len(s) or #s
end

-- Розмір — з $COLUMNS/$LINES (telnet NAWS), без запиту ESC[6n: клієнт без відповіді чекав би й смітив
local cols = tonumber(os.getenv("COLUMNS") or "") or 80
local rows = tonumber(os.getenv("LINES") or "") or 24
cols = math.max(20, math.min(cols, 120)) -- на екрані Knob термінал вужчий за 40

-- Перенесення за словами з відступом; hang — додатковий відступ наступних рядків (пункти списку)
local function wrap(text, indent, out, hang)
    local line = string.rep(" ", indent)
    local pad = line
    for word in text:gmatch("%S+") do
        if line ~= pad and width(line) + 1 + width(word) > cols - 1 then
            out[#out + 1] = line
            pad = string.rep(" ", indent + (hang or 0))
            line = pad .. word
        else
            line = (line == pad) and (pad .. word) or (line .. " " .. word)
        end
    end
    if line ~= pad then out[#out + 1] = line end
end

-- Комірки рядка таблиці
local function cells(row)
    row = row:gsub("\\|", "\1")
    local t = {}
    for c in row:gmatch("|([^|]*)") do
        t[#t + 1] = (c:gsub("\1", "\\|"):match("^%s*(.-)%s*$"))
    end
    if #t > 0 and t[#t] == "" then t[#t] = nil end
    return t
end

-- Записи команд з першої комірки: кожен `...`; самі ключі (`backup -n`, `-v`) — з командою перед ними
local function codesOf(cell)
    local t, base = {}, nil
    for code in cell:gmatch("`([^`]*)`") do
        if base and code:match("^[-+]%a") then
            code = base .. " " .. code
        else
            base = code:match("^%a[%w_%-]*") or base
        end
        t[#t + 1] = code
    end
    return t
end

-- Імена команд у першій комірці: перше слово кожного запису; a.x/y/z(...) — a.x, a.y, a.z
local function namesOf(cell)
    local n, seen = {}, {}
    local function add(w)
        w = lower(w)
        if not seen[w] then
            seen[w] = true
            n[#n + 1] = w
        end
    end
    for _i, code in ipairs(codesOf(cell)) do
        local w = code:match("^%[ ") and "[" or code:match("^%s*([%w_%.%-/]+)")
        local mod, list = (w or ""):match("^([%w_]+%.)([%w_]+/[%w_/]+)$")
        if mod then
            for f in list:gmatch("[^/]+") do add(mod .. f) end
        elseif w then
            add(w)
        end
    end
    return n
end

-- Для man -k: «pkg install», а не просто «pkg»; шляхи й записи мови (`a; b`) — не команди
local function keysOf(cell)
    local n, seen = {}, {}
    for _i, w in ipairs(namesOf(cell)) do
        if w:match("^%a[%w_%.%-]+$") then n[#n + 1], seen[w] = w, true end
    end
    for _i, code in ipairs(codesOf(cell)) do
        local cmd, sub = code:match("^(%l[%w_%-]+) (%l[%l%-]+)%f[%s\0]")
        if cmd and seen[cmd] then
            if n[1] == cmd and #n == 1 and _i == 1 then n[1] = nil end
            if not seen[cmd .. " " .. sub] then n[#n + 1] = cmd .. " " .. sub end
            seen[cmd .. " " .. sub] = true
        end
    end
    return n
end

local function isRow(l)
    return l:match("^|") and not l:match("^|%s*%-%-%-") and not l:match("^|%s*Команда%s*|")
end

local out = {}

local function emitRow(row)
    local c = cells(row)
    if #c == 0 then return end
    out[#out + 1] = ""
    for _i, code in ipairs(codesOf(c[1])) do
        wrap(BOLD .. code:gsub("\\|", "|") .. OFF, 2, out, 4)
    end
    if not c[1]:find("`") then wrap(inline(c[1]), 2, out) end
    for k = 2, #c do
        if c[k] ~= "" then wrap(inline(c[k]), 6, out) end
    end
end

local function emitLines(lines, from, to)
    local para = {}
    local function flush()
        if #para > 0 then
            wrap(inline(table.concat(para, " ")), 2, out, para[1]:match("^• ") and 2 or 0)
            para = {}
        end
    end
    local code = false
    for k = from, to do
        local l = lines[k]
        if l:match("^```") then
            flush()
            code = not code
        elseif code then
            if width(l) + 4 > cols - 1 then
                wrap(l, 4, out, 4)
            else
                out[#out + 1] = "    " .. l
            end
        elseif l:match("^#+%s") then
            flush()
            out[#out + 1] = ""
            out[#out + 1] = BOLD .. l:gsub("^#+%s*", ""):gsub("`", "") .. OFF
        elseif isRow(l) and not (lines[k + 1] or ""):match("^|%s*:?%-%-%-") then -- не заголовок таблиці
            flush()
            emitRow(l)
        elseif l:match("^|") then
            -- заголовок / роздільник таблиці
        elseif l:match("^%s*$") then
            flush()
            out[#out + 1] = ""
        elseif l:match("^%s*[-*]%s") then
            flush()
            para[1] = "• " .. l:gsub("^%s*[-*]%s+", "")
        else
            para[#para + 1] = l
        end
    end
    flush()
end

local function splitLines(s)
    local t = {}
    for l in (s .. "\n"):gmatch("(.-)\n") do t[#t + 1] = l end
    return t
end

local a1 = arg[1]
if a1 == nil then usage(2) end
if a1 == "-h" or a1 == "--help" then usage(0) end

-- Документи розділу 3 чи 7 (читаються, лише коли знадобились)
local loaded = {}
local function docsOf(sec)
    if loaded[sec] then return loaded[sec] end
    local docs = {}
    for _i, name in ipairs(pagesIn("/" .. SECTIONS[sec])) do
        if name ~= "README" or sec == 7 then
            local d = {name = name, lines = splitLines(read(SECTIONS[sec] .. "/" .. name) or ""), code = {}}
            local fenced = false -- рядки в ```: приклади, «# коментар» там — не заголовок
            for k, l in ipairs(d.lines) do
                if l:match("^%s*```") then fenced = not fenced end
                d.code[k] = fenced
            end
            docs[#docs + 1] = d
        end
    end
    loaded[sec] = docs
    return docs
end

-- Сторінка команди; сторінка з одного посилання («Те саме, що less») — та, на яку вона вказує
local function page(name)
    name = SAME[name] or name
    if name:find("/", 1, true) then return nil end
    local s = read(name)
    local other = s and s:match("^# [^\n]*\n+[^\n%[]*%[[^%]\n]+%]%(([%w_%-]+)%.md%)%.?%s*$")
    return other and read(other) or s
end

local function describe(s) -- перший рядок під заголовком
    return s:match("^# [^\n]*\n+([^\n]+)") or ""
end

-- Без пакета man сторінок команд ОС немає
local function hint()
    if read("man") then return end
    io.stderr:write("The manual is a separate package: sudo pkg install man\nShort help: help, COMMAND --help\n")
end

-- apropos
if a1 == "-k" then
    local word = arg[2] and lower(arg[2]) or usage(2)
    local seen = {}
    local function add(key, desc)
        if key == "" or seen[key] then return end
        seen[key] = true
        desc = inline(desc):gsub("\27%[[%d;]*m", "")
        local room = math.max(10, cols - 1 - #key - 3)
        if width(desc) > room then
            desc = desc:sub(1, (utf8.offset(desc, room - 2) or #desc + 1) - 1) .. "..."
        end
        out[#out + 1] = BOLD .. key .. OFF .. (desc ~= "" and " - " .. desc or "")
    end
    for _i, n in ipairs(pagesIn("")) do
        local s = read(n)
        if s and lower(s):find(word, 1, true) then add(n, describe(s)) end
    end
    for _i, sec in ipairs({3, 7}) do
        for _j, d in ipairs(docsOf(sec)) do
            for _k, l in ipairs(d.lines) do
                if isRow(l) and lower(l):find(word, 1, true) then
                    local c = cells(l)
                    add(table.concat(keysOf(c[1] or ""), ", "), c[2] or "")
                end
            end
        end
    end
    if #out == 0 then
        io.stderr:write(arg[2] .. ": nothing appropriate.\n")
        hint()
        os.exit(1)
    end
    print(table.concat(out, "\n"))
    os.exit(0)
end

local only = a1:match("^[137]$") and arg[2] and tonumber(a1)
if only then a1 = arg[2] end
local name = lower(a1)

-- NAME у заголовку окремим словом
local function wordIn(text, w)
    text = " " .. lower(text):gsub("[^%w_%.%-]", " ") .. " "
    return text:find(" " .. w .. " ", 1, true) ~= nil
end

-- Рядки таблиць, де NAME — одна з команд першої комірки, і розділи з NAME у заголовку; NAME — назва документа — увесь
local function entries(sec)
    local hit = false
    local ranges = {}
    for _i, d in ipairs(docsOf(sec)) do
        if d.name == name and only then
            emitLines(d.lines, 1, #d.lines)
            return true
        end
    end
    for _i, d in ipairs(docsOf(sec)) do
        do
            local lines, last = d.lines, 0
            local inside = {}
            for k, l in ipairs(lines) do
                local hashes, title = l:match("^(#+)%s+(.*)")
                if hashes and k > last and not d.code[k] and #hashes > 1 and wordIn(title, name) then
                    last = #lines
                    for m = k + 1, #lines do
                        local h2 = lines[m]:match("^(#+)%s")
                        if h2 and not d.code[m] and #h2 <= #hashes then
                            last = m - 1
                            break
                        end
                    end
                    ranges[#ranges + 1] = {lines, k, last}
                    hit = true
                end
                inside[k] = k <= last
            end
            for k, l in ipairs(lines) do -- рядки з цих розділів надрукує сам розділ
                if not inside[k] and not d.code[k] and isRow(l) then
                    for _j, n in ipairs(namesOf(cells(l)[1] or "")) do
                        if n == name then
                            hit = true
                            emitRow(l)
                            break
                        end
                    end
                end
            end
        end
    end
    for _i, r in ipairs(ranges) do emitLines(r[1], r[2], r[3]) end
    return hit
end

-- Згадка в тексті: `NAME`, `NAME ...`, NAME( — не частина довшого імені
local function mentioned(l)
    local from = 1
    while true do
        local s, e = l:find(name, from, true)
        if not s then return false end
        local before, after = l:sub(s - 1, s - 1), l:sub(e + 1, e + 1)
        if s == 1 then before = "" end
        if after == "(" and not before:match("[%w_%.:]") then return true end
        if before == "`" and (after == "`" or after == " ") then return true end
        from = e + 1
    end
end

local function mentions(sec)
    local n = 0
    for _i, d in ipairs(docsOf(sec)) do
        local lines = d.lines
        local done = 0 -- останній надрукований рядок
        for k, l in ipairs(lines) do
            if n >= 12 then return true end
            if k > done and not d.code[k] and not l:match("^#") and mentioned(lower(l)) then
                if l:match("^|") then
                    emitRow(l)
                    done = k
                else
                    -- пункт списку (з його продовженням) або абзац навколо
                    local function item(x) return lines[x]:match("^%s*[-*]%s") end
                    local function stop(x) return lines[x]:match("^%s*$") or lines[x]:match("^[#|]") or lines[x]:match("^%s*```") end
                    local s, e = k, k
                    while s > 1 and not item(s) and not stop(s - 1) do s = s - 1 end
                    while e < #lines and not stop(e + 1) and not item(e + 1) do e = e + 1 end
                    out[#out + 1] = ""
                    emitLines(lines, s, e)
                    done = e
                end
                n = n + 1
            end
        end
    end
    return n > 0
end

local found = false
if only ~= 3 and only ~= 7 then
    local s = page(name)
    if s then
        local lines = splitLines(s)
        emitLines(lines, 1, #lines)
        found = true
        -- Є й модуль Lua з таким ім'ям
        if type(_G[name]) == "table" and #pagesIn("/lua") > 0 then
            out[#out + 1] = "  Lua: " .. BOLD .. "man 3 " .. name .. OFF
        end
    end
end
for _i, find in ipairs({entries, mentions}) do
    for _j, sec in ipairs({3, 7}) do
        if not found and (not only or only == sec) then found = find(sec) end
    end
end

if not found then
    io.stderr:write("No manual entry for " .. a1 .. "\n")
    hint()
    os.exit(1)
end

while out[1] == "" do table.remove(out, 1) end
-- без порожніх рядків підряд
local clean = {}
for _i, l in ipairs(out) do
    if not (l == "" and clean[#clean] == "") then clean[#clean + 1] = l end
end
local text = table.concat(clean, "\n") .. "\n"

if tty and term.stdin() ~= "none" and #clean > rows - 1 then
    local tmp = os.tmpname()
    local f = io.open(tmp, "wb")
    if f then
        f:write(text)
        f:close()
        os.execute("less " .. tmp)
        os.remove(tmp)
        os.exit(0)
    end
end
io.write(text)
