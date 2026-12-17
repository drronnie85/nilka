-- @name    man
-- @desc    Manual pages from the nilka documentation
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin). Довідка — docs/*.md, які збірка кладе в /rom/share/doc:
--   man NAME     — рядки таблиць команд (shell/*.md), розділи з NAME у заголовку, згадки NAME( у Lua API
--   man -k WORD  — короткий список команд, де трапляється WORD (як apropos)
-- У термінал — через less, якщо не влазить на екран. Коди: 0, 1 — нічого не знайдено, 2 — аргументи.
local DOC = "/rom/share/doc"
local DOCS = {}
for _i, dir in ipairs({"shell", "lua"}) do
    for _j, e in ipairs(fs.list(DOC .. "/" .. dir) or {}) do
        if e.name ~= "README.md" or dir == "shell" then DOCS[#DOCS + 1] = dir .. "/" .. e.name end
    end
end
DOCS[#DOCS + 1] = "hardware.md"

local function usage(code)
    io.stderr:write("usage: man NAME | man -k WORD\n")
    os.exit(code)
end

local tty = term.isatty(1)
local BOLD, OFF = tty and "\27[1m" or "", tty and "\27[0m" or ""

local function read(name)
    local f = io.open(DOC .. "/" .. name, "rb")
    if not f then return nil end
    local s = f:read("a")
    f:close()
    return s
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
cols = math.max(40, math.min(cols, 120))

-- Перенесення за словами з відступом
local function wrap(text, indent, out)
    local pad = string.rep(" ", indent)
    local line = pad
    for word in text:gmatch("%S+") do
        if line ~= pad and width(line) + 1 + width(word) > cols - 1 then
            out[#out + 1] = line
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

-- Імена команд у першій комірці: перше слово кожного `...`
local function namesOf(cell)
    local n, seen = {}, {}
    for code in cell:gmatch("`([^`]*)`") do
        local w = code:match("^%s*%[?%s*([%w_%.%-/]+)")
        if w and not seen[lower(w)] then
            seen[lower(w)] = true
            n[#n + 1] = lower(w)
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
    for code in c[1]:gmatch("`([^`]*)`") do
        wrap(BOLD .. code:gsub("\\|", "|") .. OFF, 2, out)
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
            wrap(inline(table.concat(para, " ")), 2, out)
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
            out[#out + 1] = "    " .. l
        elseif l:match("^#+%s") then
            flush()
            out[#out + 1] = ""
            out[#out + 1] = BOLD .. l:gsub("^#+%s*", "") .. OFF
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

local docs = {}
for _i, name in ipairs(DOCS) do
    local s = read(name)
    if s then docs[#docs + 1] = {name = name, lines = splitLines(s)} end
end
if #docs == 0 then
    io.stderr:write("man: no documentation in " .. DOC .. "\n")
    os.exit(1)
end

-- apropos
if a1 == "-k" then
    local word = arg[2] and lower(arg[2]) or usage(2)
    local seen = {}
    for _i, d in ipairs(docs) do
        for _k, l in ipairs(d.lines) do
            if isRow(l) and lower(l):find(word, 1, true) then
                local c = cells(l)
                local names = namesOf(c[1] or "")
                local key = table.concat(names, ", ")
                if key ~= "" and not seen[key] then
                    seen[key] = true
                    local desc = inline(c[2] or ""):gsub("\27%[[%d;]*m", "")
                    if width(desc) > cols - #key - 6 then
                        desc = desc:sub(1, math.max(10, cols - #key - 9)):gsub("[\128-\191]*$", ""):gsub("[\192-\255]$", "") .. "..."
                    end
                    out[#out + 1] = BOLD .. key .. OFF .. " - " .. desc
                end
            end
        end
    end
    if #out == 0 then
        io.stderr:write(arg[2] .. ": nothing appropriate.\n")
        os.exit(1)
    end
    print(table.concat(out, "\n"))
    os.exit(0)
end

local name = lower(a1)
local found = 0

-- 1. Рядки таблиць команд, де NAME — одна з команд першої комірки
for _i, d in ipairs(docs) do
    for _k, l in ipairs(d.lines) do
        if isRow(l) then
            local c = cells(l)
            for _j, n in ipairs(namesOf(c[1] or "")) do
                if n == name then
                    emitRow(l)
                    found = found + 1
                    break
                end
            end
        end
    end
end

-- 2. Розділи, у заголовку яких є NAME окремим словом
local function wordIn(text, w)
    text = " " .. lower(text):gsub("[^%w_%.%-]", " ") .. " "
    return text:find(" " .. w:gsub("%p", "%%%0") .. " ") ~= nil
end
for _i, d in ipairs(docs) do
    local lines = d.lines
    local code, fenced = {}, false -- рядки в ```: «# коментар» там — не заголовок
    for k, l in ipairs(lines) do
        if l:match("^```") then fenced = not fenced end
        code[k] = fenced
    end
    for k, l in ipairs(lines) do
        local hashes, title = l:match("^(#+)%s+(.*)")
        if hashes and not code[k] and #hashes > 1 and wordIn(title, name) then
            local e = #lines
            for m = k + 1, #lines do
                local h2 = lines[m]:match("^(#+)%s")
                if h2 and not code[m] and #h2 <= #hashes then
                    e = m - 1
                    break
                end
            end
            emitLines(lines, k, e)
            found = found + 1
        end
    end
end

-- 3. Нічого — згадки NAME( чи `NAME у тексті (Lua API: man ui.ask, man display.text)
if found == 0 then
    local pat1, pat2 = name .. "(", "`" .. name
    for _i, d in ipairs(docs) do
        local lines = d.lines
        for k, l in ipairs(lines) do
            local ll = lower(l)
            if ll:find(pat1, 1, true) or ll:find(pat2 .. "`", 1, true) or ll:find(pat2 .. "(", 1, true) then
                if isRow(l) then
                    emitRow(l)
                else
                    -- пункт списку (з його продовженням) або абзац навколо
                    local function item(x) return lines[x]:match("^%s*[-*]%s") end
                    local function stop(x) return lines[x]:match("^%s*$") or lines[x]:match("^#") or lines[x]:match("^|") end
                    local s, e = k, k
                    while s > 1 and not item(s) and not stop(s - 1) do s = s - 1 end
                    if not item(s) then
                        while s > 1 and not stop(s - 1) do s = s - 1 end
                    end
                    while e < #lines and not stop(e + 1) and not (item(s) and item(e + 1)) do e = e + 1 end
                    out[#out + 1] = ""
                    emitLines(lines, s, e)
                end
                found = found + 1
                if found >= 12 then break end
            end
        end
    end
end

if found == 0 then
    io.stderr:write("No manual entry for " .. a1 .. "\n")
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
