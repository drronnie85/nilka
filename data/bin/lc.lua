-- @name    Lua Commander
-- @desc    Двопанельний файловий менеджер для консолі (telnet / USB-COM), як mc (lc — Lua Commander)
-- @author  nilka
-- @version 1.0
-- @icon    directory

-- Запуск з консолі: просто `lc` (файл у /flash/bin — це PATH) або `lua /flash/bin/lc.lua`.
-- Клавіші: ↑↓ PgUp PgDn Home End — рух, Enter — увійти / переглянути, Backspace — вгору, Tab — інша панель,
-- Space / Insert — позначити, F3/3 — перегляд, F5/5 — копіювати, F6/6 — перемістити/перейменувати,
-- F7/7 — нова папка, F8/8/Delete — видалити, ^R — оновити, = — інша панель тут же, F10/0/q — вихід.

if not term.available then
    ui.alert("Lua Commander", "Запускається з консолі: telnet або USB-COM — просто lc")
    return
end

-- ------------------------------------------------------------ буферизований вивід
-- Кожен term.* — окремий запис у з'єднання (через telnet — окремий пакет, кадр ішов секундами).
-- Тут усе збирається в буфер і йде одним записом перед очікуванням клавіші.

local raw = term
local buf = {}
local function out(s) buf[#buf + 1] = s end
local function flush()
    if #buf > 0 then
        raw.write(table.concat(buf))
        buf = {}
    end
end

local SGR = { black = 0, red = 1, green = 2, yellow = 3, blue = 4, magenta = 5, cyan = 6, white = 7 }
local function sgr(c, bg)
    if c == nil or c == "default" then return bg and "49" or "39" end
    local bright = c:match("^bright_(.+)")
    local n = SGR[bright or c] or 7
    return tostring((bright and (bg and 100 or 90) or (bg and 40 or 30)) + n)
end
local STYLES = { bold = 1, dim = 2, italic = 3, underline = 4, blink = 5, reverse = 7, reset = 0 }

local term = setmetatable({
    write = function(...)
        for _, s in ipairs({ ... }) do out(tostring(s)) end
    end,
    move = function(c, r) out(string.format("\27[%d;%dH", r, c)) end,
    color = function(fg, bg) out("\27[" .. sgr(fg, false) .. (bg and (";" .. sgr(bg, true)) or "") .. "m") end,
    style = function(...)
        for _, s in ipairs({ ... }) do out("\27[" .. (STYLES[s] or 0) .. "m") end
    end,
    reset = function() out("\27[0m") end,
    clear = function() out("\27[0m\27[2J\27[H") end,
    clear_line = function() out("\27[K") end,
    cursor = function(show) out(show and "\27[?25h" or "\27[?25l") end,
    getkey = function(t)
        flush()
        return raw.getkey(t)
    end,
    alt_screen = function(on)
        flush()
        raw.alt_screen(on)
    end,
}, { __index = raw })

local function print(s)
    out((s or "") .. "\n")
end

local COLS, ROWS = term.size()
if COLS < 40 or ROWS < 10 then COLS, ROWS = 80, 24 end

-- ------------------------------------------------------------ рядки (UTF-8)

local function ulen(s)
    return utf8.len(s) or #s
end

-- Обрізати / доповнити пробілами до w символів
local function fit(s, w)
    local n = ulen(s)
    if n > w then
        if w <= 1 then return string.sub(s, 1, w) end
        local cut = utf8.offset(s, w) -- початок w-го символу
        return string.sub(s, 1, (cut or w) - 1) .. "~"
    end
    return s .. string.rep(" ", w - n)
end

-- Обрізати зліва (довгі шляхи): "...кінець"
local function fitLeft(s, w)
    local n = ulen(s)
    if n <= w then return s end
    local start = utf8.offset(s, n - w + 2) or 1
    return "…" .. string.sub(s, start)
end

local function human(n)
    if n < 1024 then return tostring(n) end
    if n < 1024 * 1024 then return string.format("%.1fK", n / 1024) end
    if n < 1024 * 1024 * 1024 then return string.format("%.1fM", n / 1048576) end
    return string.format("%.1fG", n / 1073741824)
end

local function join(dir, name)
    if dir == "/" then return "/" .. name end
    return dir .. "/" .. name
end

local function parent(p)
    local up = p:match("^(.*)/[^/]*$")
    if not up or up == "" then return "/" end
    return up
end

local function base(p)
    return p:match("([^/]+)$") or p
end

-- ------------------------------------------------------------ панелі

local function listDir(path)
    local items = {}
    if path == "/" then
        local l = fs.list("/")
        if l and #l > 0 then
            items = l
        else
            for _, r in ipairs({ "home", "sd", "flash", "etc", "tmp", "var" }) do
                if fs.exists("/" .. r) then items[#items + 1] = { name = r, dir = true, size = 0 } end
            end
        end
    else
        local l, err = fs.list(path)
        if not l then return nil, err end
        items = l
    end
    table.sort(items, function(a, b)
        if a.dir ~= b.dir then return a.dir end
        return a.name:lower() < b.name:lower()
    end)
    if path ~= "/" then table.insert(items, 1, { name = "..", dir = true, size = 0, up = true }) end
    return items
end

local function newPanel(path)
    return { path = path, items = {}, cur = 1, top = 1, marked = {} }
end

local panels = { newPanel(fs.isdir("/home") and "/home" or "/"), newPanel("/") }
local active = 1
local status, statusErr = "", false

local function reload(p, keepName)
    local items, err = listDir(p.path)
    if not items then
        status, statusErr = err or ("не відкривається " .. p.path), true
        p.path = parent(p.path)
        items = listDir(p.path) or {}
    end
    p.items = items
    p.marked = {}
    p.cur = 1
    if keepName then
        for i, it in ipairs(items) do
            if it.name == keepName then p.cur = i break end
        end
    end
    p.top = 1
end

local function current(p)
    return p.items[p.cur]
end

-- Позначені, а якщо нема — під курсором (крім "..")
local function selection(p)
    local sel = {}
    for i, it in ipairs(p.items) do
        if p.marked[it.name] then sel[#sel + 1] = it end
    end
    if #sel == 0 then
        local it = current(p)
        if it and not it.up then sel[1] = it end
    end
    return sel
end

-- ------------------------------------------------------------ малювання

local LIST_ROWS = ROWS - 5 -- рамка зверху, підсумок, рамка знизу, статус, клавіші
local PW = math.floor(COLS / 2)

local function drawPanel(i)
    local p = panels[i]
    local x = (i - 1) * PW + 1
    local w = (i == 2) and (COLS - PW) or PW
    local inner = w - 2
    local isActive = i == active
    -- прокрутка
    if p.cur < p.top then p.top = p.cur end
    if p.cur >= p.top + LIST_ROWS then p.top = p.cur - LIST_ROWS + 1 end

    term.color("bright_white", "blue")
    -- верхня рамка зі шляхом
    local title = " " .. fitLeft(p.path, inner - 4) .. " "
    local left = math.floor((inner - ulen(title)) / 2)
    term.move(x, 1)
    term.write("┌" .. string.rep("─", left))
    if isActive then term.color("black", "cyan") end
    term.write(title)
    term.color("bright_white", "blue")
    term.write(string.rep("─", inner - left - ulen(title)) .. "┐")

    local sizeW = 7
    local nameW = inner - sizeW - 1
    for r = 1, LIST_ROWS do
        local idx = p.top + r - 1
        local it = p.items[idx]
        term.move(x, r + 1)
        term.color("bright_white", "blue")
        term.write("│")
        if it then
            local name = it.dir and (it.up and ".." or "/" .. it.name) or it.name
            local size = it.up and "UP--DIR" or (it.dir and "DIR" or human(it.size))
            local line = fit(name, nameW) .. " " .. string.rep(" ", sizeW - #size) .. size
            if isActive and idx == p.cur then
                term.color(p.marked[it.name] and "bright_yellow" or "black", "cyan")
            elseif p.marked[it.name] then
                term.color("bright_yellow", "blue")
            elseif it.dir then
                term.color("bright_white", "blue")
                term.style("bold")
            elseif it.name:match("%.lua$") or it.name:match("%.sh$") then
                term.color("bright_green", "blue")
            else
                term.color("bright_cyan", "blue")
            end
            term.write(line)
            term.reset()
        else
            term.color("bright_white", "blue")
            term.write(string.rep(" ", inner))
        end
        term.color("bright_white", "blue")
        term.write("│")
    end

    -- підсумок: позначені або поточний файл
    local info
    local n, total = 0, 0
    for _, it in ipairs(p.items) do
        if p.marked[it.name] then n = n + 1 total = total + (it.dir and 0 or it.size) end
    end
    if n > 0 then
        info = string.format(" позначено %d: %s ", n, human(total))
    else
        local it = current(p)
        info = it and (" " .. (it.up and ".." or it.name) .. (it.dir and "" or ("  " .. human(it.size))) .. " ") or ""
    end
    term.move(x, LIST_ROWS + 2)
    term.color("bright_white", "blue")
    term.write("├" .. fit(info, inner) .. "┤")
    term.move(x, LIST_ROWS + 3)
    term.write("└" .. string.rep("─", inner) .. "┘")
    term.reset()
end

local KEYS = { { "1", "Допомога" }, { "3", "Перегляд" }, { "5", "Копія" }, { "6", "Перенос" },
               { "7", "Папка" }, { "8", "Видалити" }, { "0", "Вихід" } }

local function drawBar()
    term.move(1, ROWS)
    local used = 0
    local slot = math.floor(COLS / #KEYS)
    for _, k in ipairs(KEYS) do
        term.color("bright_white", "default")
        term.write(k[1])
        term.color("black", "cyan")
        local txt = fit(k[2], slot - #k[1])
        term.write(txt)
        used = used + slot
    end
    term.reset()
    if used < COLS then term.write(string.rep(" ", COLS - used)) end
end

local function drawStatus()
    term.move(1, ROWS - 1)
    if statusErr then term.color("bright_red") end
    term.write(fit(status, COLS - 1))
    term.reset()
end

local function draw()
    drawPanel(1)
    drawPanel(2)
    drawStatus()
    drawBar()
end

-- ------------------------------------------------------------ діалоги в рядку статусу

-- Рядок з початковим значенням: Enter — текст, Esc — nil
local function input(prompt, value)
    value = value or ""
    term.cursor(true)
    while true do
        term.move(1, ROWS - 1)
        term.color("black", "bright_white")
        term.write(prompt)
        term.reset()
        term.write(" " .. value)
        term.clear_line()
        local k = term.getkey()
        if k == "enter" then
            term.cursor(false)
            return value
        elseif k == "esc" or k == "ctrl+c" or k == nil then
            term.cursor(false)
            return nil
        elseif k == "backspace" then
            local n = ulen(value)
            if n > 0 then value = string.sub(value, 1, (utf8.offset(value, n) or #value) - 1) end
        elseif k == "ctrl+u" then
            value = ""
        elseif ulen(k) == 1 then
            value = value .. k
        end
    end
end

local function confirm(question)
    term.move(1, ROWS - 1)
    term.color("black", "bright_yellow")
    term.write(question .. " (y/n)")
    term.reset()
    term.clear_line()
    local k = term.getkey()
    return k == "y" or k == "Y" or k == "н" or k == "Н" or k == "enter"
end

local function say(text, err)
    status, statusErr = text, err or false
    drawStatus()
    flush() -- одразу видно (прогрес копіювання)
end

-- ------------------------------------------------------------ операції

local function copyFile(src, dst)
    local fi, e1 = io.open(src, "rb")
    if not fi then return false, e1 or ("не відкривається " .. src) end
    local fo, e2 = io.open(dst, "wb")
    if not fo then
        fi:close()
        return false, e2 or ("не створюється " .. dst)
    end
    while true do
        local chunk = fi:read(16384)
        if not chunk then break end
        local ok, e3 = fo:write(chunk)
        if not ok then
            fi:close() fo:close()
            return false, e3 or "помилка запису"
        end
    end
    fi:close()
    fo:close()
    return true
end

local function copyTree(src, dst)
    if fs.isdir(src) then
        if dst == src or dst:sub(1, #src + 1) == src .. "/" then
            return false, "не можна копіювати папку в саму себе"
        end
        if not fs.isdir(dst) and not fs.mkdir(dst) then return false, "не створюється " .. dst end
        for _, e in ipairs(fs.list(src) or {}) do
            local ok, err = copyTree(join(src, e.name), join(dst, e.name))
            if not ok then return false, err end
        end
        return true
    end
    say("Копіюю " .. base(src) .. " ...")
    return copyFile(src, dst)
end

local function removeTree(p)
    if fs.isdir(p) then
        for _, e in ipairs(fs.list(p) or {}) do
            local ok, err = removeTree(join(p, e.name))
            if not ok then return false, err end
        end
    end
    if not fs.remove(p) then return false, "не видаляється " .. p end
    return true
end

-- Куди класти: існуюча папка — всередину, інакше (один елемент) — під цим ім'ям
local function target(dest, it, count)
    if fs.isdir(dest) then return join(dest, it.name) end
    if count == 1 then return dest end
    return nil
end

local function transfer(move)
    local p, other = panels[active], panels[3 - active]
    local sel = selection(p)
    if #sel == 0 then
        say("Нічого не вибрано (курсор на «..»)", true)
        return
    end
    local what = #sel == 1 and sel[1].name or (#sel .. " елементів")
    local dest = input((move and "Перенести " or "Копіювати ") .. what .. " у:",
        (move and #sel == 1 and other.path == p.path) and sel[1].name or other.path)
    if not dest or dest == "" then
        say("")
        return
    end
    if dest:sub(1, 1) ~= "/" then dest = join(p.path, dest) end
    local all = false
    local done = 0
    for _, it in ipairs(sel) do
        local src = join(p.path, it.name)
        local dst = target(dest, it, #sel)
        if not dst then
            say("Немає папки " .. dest, true)
            break
        end
        if dst ~= src then
            if fs.exists(dst) and not all then
                term.move(1, ROWS - 1)
                term.color("black", "bright_yellow")
                term.write(base(dst) .. " уже є. Замінити? (y/n/a — усі)")
                term.reset()
                term.clear_line()
                local k = term.getkey()
                if k == "a" then
                    all = true
                elseif k ~= "y" then
                    goto continue
                end
            end
            if fs.exists(dst) and fs.isdir(dst) ~= fs.isdir(src) then removeTree(dst) end
            local ok, err
            if move then
                ok = fs.rename(src, dst)
                if not ok then -- інший том: копія + видалення
                    ok, err = copyTree(src, dst)
                    if ok then ok, err = removeTree(src) end
                end
            else
                ok, err = copyTree(src, dst)
            end
            if not ok then
                say(err or "помилка", true)
                reload(panels[1]) reload(panels[2])
                return
            end
            done = done + 1
        end
        ::continue::
    end
    say((move and "Перенесено: " or "Скопійовано: ") .. done)
    local keep = current(p) and current(p).name
    reload(p, keep)
    if other.path ~= p.path then reload(other, current(other) and current(other).name) end
end

local function mkdir()
    local p = panels[active]
    local name = input("Нова папка:", "")
    if not name or name == "" then say("") return end
    local path = name:sub(1, 1) == "/" and name or join(p.path, name)
    if fs.mkdir(path) then
        say("Створено " .. path)
        reload(p, base(path))
    else
        say("Не вдалося створити " .. path, true)
    end
end

local function delete()
    local p = panels[active]
    local sel = selection(p)
    if #sel == 0 then
        say("Нічого не вибрано (курсор на «..»)", true)
        return
    end
    local what = #sel == 1 and (sel[1].dir and "папку " or "файл ") .. sel[1].name or (#sel .. " елементів")
    if not confirm("Видалити " .. what .. "?") then
        say("")
        return
    end
    local n = 0
    for _, it in ipairs(sel) do
        local ok, err = removeTree(join(p.path, it.name))
        if not ok then
            say(err, true)
            break
        end
        n = n + 1
    end
    if not statusErr then say("Видалено: " .. n) end
    local cur = p.cur
    reload(p)
    p.cur = math.min(cur, #p.items)
    local o = panels[3 - active]
    if o.path == p.path then reload(o) end
end

-- Перегляд файлу: ↑↓ PgUp PgDn Home End, q / Esc / F3 — назад
local function view(path)
    local f = io.open(path, "rb")
    if not f then
        say("Не відкривається " .. path, true)
        return
    end
    local data = f:read(256 * 1024) or ""
    f:close()
    local lines = {}
    for l in (data .. "\n"):gmatch("(.-)\r?\n") do
        lines[#lines + 1] = l:gsub("[%z\1-\8\11-\31\127]", "."):gsub("\t", "    ")
    end
    if lines[#lines] == "" then lines[#lines] = nil end
    local top, page = 1, ROWS - 1
    while true do
        term.move(1, 1)
        term.color("black", "cyan")
        local last = math.min(#lines, top + page - 1)
        term.write(fit(" " .. path .. string.format("   %d-%d/%d", top, last, #lines), COLS))
        term.reset()
        for r = 1, page do
            term.move(1, r + 1)
            term.write(fit(lines[top + r - 1] or "", COLS))
        end
        local k = term.getkey()
        if k == "q" or k == "esc" or k == "f3" or k == "3" or k == "f10" or k == nil then break
        elseif k == "down" or k == "enter" then top = top + 1
        elseif k == "up" then top = top - 1
        elseif k == "pgdn" or k == " " then top = top + page
        elseif k == "pgup" then top = top - page
        elseif k == "home" then top = 1
        elseif k == "end" then top = #lines - page + 1
        end
        top = math.max(1, math.min(top, math.max(1, #lines - page + 1)))
    end
    term.clear()
end

local function help()
    term.clear()
    term.move(1, 1)
    term.color("bright_cyan")
    print("Lua Commander — клавіші\n")
    term.reset()
    print("  ↑ ↓ PgUp PgDn Home End   рух")
    print("  Enter                    увійти в папку / переглянути файл")
    print("  Backspace                у батьківську папку")
    print("  Tab                      інша панель")
    print("  Space, Insert            позначити (кілька — для копії/переносу/видалення)")
    print("  + / -                    позначити все / зняти позначки")
    print("  F3 або 3                 перегляд файлу")
    print("  F5 або 5                 копіювати в іншу панель (шлях можна змінити)")
    print("  F6 або 6                 перенести / перейменувати")
    print("  F7 або 7                 нова папка")
    print("  F8, 8, Delete            видалити (з підтвердженням)")
    print("  =                        інша панель — та сама папка")
    print("  ^R                       оновити")
    print("  F10, 0, q                вийти")
    print("\nБудь-яка клавіша — назад")
    term.getkey()
    term.clear()
end

-- ------------------------------------------------------------ головний цикл

term.alt_screen(true)
term.cursor(false)
term.clear()
reload(panels[1])
reload(panels[2])
status = "F1/1 — допомога"

while true do
    draw()
    local k = term.getkey()
    local p = panels[active]
    if k == nil or k == "f10" or k == "0" or k == "q" then
        break
    end
    if status ~= "" and not (k == "up" or k == "down") then status, statusErr = "", false end
    if k == "up" then p.cur = math.max(1, p.cur - 1)
    elseif k == "down" then p.cur = math.min(#p.items, p.cur + 1)
    elseif k == "pgup" then p.cur = math.max(1, p.cur - LIST_ROWS)
    elseif k == "pgdn" then p.cur = math.min(#p.items, p.cur + LIST_ROWS)
    elseif k == "home" then p.cur = 1
    elseif k == "end" then p.cur = #p.items
    elseif k == "tab" or k == "left" or k == "right" then
        if k == "tab" or (k == "left") == (active == 2) then active = 3 - active end
    elseif k == "enter" then
        local it = current(p)
        if it then
            if it.up then
                local was = base(p.path)
                p.path = parent(p.path)
                reload(p, was)
            elseif it.dir then
                p.path = join(p.path, it.name)
                reload(p)
            else
                view(join(p.path, it.name))
            end
        end
    elseif k == "backspace" then
        if p.path ~= "/" then
            local was = base(p.path)
            p.path = parent(p.path)
            reload(p, was)
        end
    elseif k == " " or k == "insert" then
        local it = current(p)
        if it and not it.up then p.marked[it.name] = not p.marked[it.name] or nil end
        p.cur = math.min(#p.items, p.cur + 1)
    elseif k == "+" then
        for _, it in ipairs(p.items) do
            if not it.up then p.marked[it.name] = true end
        end
    elseif k == "-" then
        p.marked = {}
    elseif k == "f1" or k == "1" then help()
    elseif k == "f3" or k == "3" then
        local it = current(p)
        if it and not it.dir then view(join(p.path, it.name)) end
    elseif k == "f5" or k == "5" then transfer(false)
    elseif k == "f6" or k == "6" then transfer(true)
    elseif k == "f7" or k == "7" then mkdir()
    elseif k == "f8" or k == "8" or k == "delete" then delete()
    elseif k == "=" then
        local o = panels[3 - active]
        o.path = p.path
        reload(o)
    elseif k == "f2" or k == "f4" or k == "f9" then
        say("Клавіша " .. k .. " не використовується")
    elseif k == "ctrl+r" then
        reload(p, current(p) and current(p).name)
        reload(panels[3 - active], current(panels[3 - active]) and current(panels[3 - active]).name)
    elseif ulen(k) > 1 and status == "" then
        say("Невідома клавіша: " .. k .. " (замість F-клавіш — цифри)")
    end
end

term.reset()
term.cursor(true)
flush()
term.alt_screen(false)
