-- @name    less
-- @desc    View text page by page
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin); more — те саме. Без термінала (конвеєр, файл) — просто виводить текст.
-- Клавіші: space/f/PgDn, b/PgUp, j/Enter/↓, k/↑, g/Home/<, G/End/>, / — пошук (шаблон Lua), n — далі, q — вийти.
local tu = require("termui")
local prog = (arg[0] or "less"):match("([^/]+)%.lua$") or "less"
if arg[1] == "-h" or arg[1] == "--help" then
    print("usage: " .. prog .. " [FILE...]  (q quit, space/b page, / search, n next)")
    os.exit(0)
end

local parts = {}
if #arg == 0 then
    if term.stdin() == "pipe" then parts[1] = io.read("a") end
else
    for _i, f in ipairs(arg) do
        local h, err = io.open(f, "rb")
        if not h then
            io.stderr:write(prog, ": ", f, ": ", tostring(err):gsub("^[^:]*: ", ""), "\n")
            os.exit(1)
        end
        parts[#parts + 1] = h:read("a")
        h:close()
    end
end
local data = table.concat(parts)
if not (term.isatty(1) and term.stdin() ~= "none") then
    io.write(data)
    os.exit(0)
end

local lines = tu.lines(data)
local name = arg[1] or "(stdin)"
local cols, rows = term.size()
local page = rows - 1
local top, search = 0, ""
local maxTop = math.max(0, #lines - page)

local function find(from)
    for i = from, #lines do
        local ok, hit = pcall(string.find, lines[i], search)
        if not ok then hit = lines[i]:find(search, 1, true) end
        if hit then return i - 1 end
    end
end

term.alt_screen(true)
term.cursor(false)
while true do
    local scr = {"\27[H"}
    for r = 1, page do
        local l = lines[top + r]
        scr[#scr + 1] = (l and tu.clip(l, 0, cols) or "~") .. "\27[K\r\n"
    end
    local last = math.min(#lines, top + page)
    local st = string.format("%s  %d-%d/%d (%d%%)  q quit, space/b page, / search", name, #lines == 0 and 0 or top + 1,
        last, #lines, #lines == 0 and 100 or last * 100 // #lines)
    scr[#scr + 1] = "\27[7m" .. tu.clip(st, 0, cols - 1) .. "\27[0m\27[K"
    term.write(table.concat(scr))
    local k = term.getkey()
    if k == nil or k == "q" or k == "Q" or k == "ctrl+c" then break end
    if k == " " or k == "f" or k == "pgdn" then top = top + page
    elseif k == "b" or k == "pgup" then top = top - page
    elseif k == "j" or k == "enter" or k == "down" then top = top + 1
    elseif k == "k" or k == "up" then top = top - 1
    elseif k == "g" or k == "home" or k == "<" then top = 0
    elseif k == "G" or k == "end" or k == ">" then top = maxTop
    elseif k == "/" or k == "n" then
        if k == "/" then
            local q = tu.prompt(rows, "/")
            if q and q ~= "" then search = q end
        end
        if search ~= "" then top = find(top + 2) or top end
    end
    top = math.max(0, math.min(top, maxTop))
end
term.cursor(true)
term.alt_screen(false)
