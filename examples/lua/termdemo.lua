-- @name    Консольне демо
-- @desc    Інтерактивна програма для telnet / USB-консолі: меню стрілками, io.read, змійка
-- @author  nilka
-- @version 1.0
-- @icon    keyboard

-- Запуск: з консолі (telnet або USB-COM) — `lua /flash/lua/termdemo.lua` або `termdemo.lua` у папці.
-- Без термінала (з Files) io.read відкриває діалог вводу, а term.getkey недоступний.

if not term.available then
    local name = io.read() or "?"
    ui.alert("Консольне демо", "Привіт, " .. name .. "! Решта демо — у telnet / USB-консолі.")
    return
end

local function title(s)
    term.color("bright_cyan")
    term.style("bold")
    print(s)
    term.reset()
end

-- Меню: ↑↓ — вибір, Enter — так, q / Esc — вийти
local function menu(caption, items)
    local sel = 1
    term.cursor(false)
    while true do
        term.clear()
        title(caption)
        print()
        for i, it in ipairs(items) do
            if i == sel then
                term.color("black", "bright_green")
                term.write(" > " .. it .. " ")
                term.reset()
                print()
            else
                print("   " .. it)
            end
        end
        term.color("bright_black")
        print("\n↑↓ — вибір, Enter — ок, q — вихід")
        term.reset()
        local k = term.getkey()
        if k == "up" then
            sel = sel > 1 and sel - 1 or #items
        elseif k == "down" then
            sel = sel < #items and sel + 1 or 1
        elseif k == "enter" then
            term.cursor(true)
            return sel
        elseif k == "q" or k == "esc" then
            term.cursor(true)
            return nil
        end
    end
end

local function guess()
    term.clear()
    title("Вгадай число від 1 до 100")
    local n, tries = math.random(100), 0
    while true do
        io.write("Твоя спроба: ")
        local g = io.read("n")
        if g == nil then return end
        tries = tries + 1
        if g < n then
            print("Більше")
        elseif g > n then
            print("Менше")
        else
            term.color("bright_green")
            print(string.format("Вгадав за %d спроб!", tries))
            term.reset()
            term.readline("Enter — назад")
            return
        end
    end
end

local function snake()
    local cols, rows = term.size()
    local W, H = math.min(cols - 2, 40), math.min(rows - 4, 18)
    local body = { { x = W // 2, y = H // 2 } }
    local dx, dy = 1, 0
    local food
    local function place()
        repeat
            food = { x = math.random(1, W), y = math.random(1, H) }
            local busy = false
            for _, p in ipairs(body) do busy = busy or (p.x == food.x and p.y == food.y) end
        until not busy
    end
    place()
    term.alt_screen(true)
    term.cursor(false)
    term.clear()
    -- рамка
    term.color("bright_black")
    term.move(1, 2)
    term.write("+" .. string.rep("-", W) .. "+")
    for y = 1, H do
        term.move(1, y + 2)
        term.write("|")
        term.move(W + 2, y + 2)
        term.write("|")
    end
    term.move(1, H + 3)
    term.write("+" .. string.rep("-", W) .. "+")
    term.reset()
    local function cell(p, s, fg)
        term.move(p.x + 1, p.y + 2)
        term.color(fg)
        term.write(s)
    end
    cell(food, "*", "bright_red")
    cell(body[1], "@", "bright_green")
    local score, delay = 0, 160
    while true do
        term.move(1, 1)
        term.color("bright_white")
        term.write(string.format("Змійка  рахунок: %d   (стрілки, q — вихід) ", score))
        -- клавіші за час кроку (беремо останній напрямок)
        local t0 = sys.millis()
        while sys.millis() - t0 < delay do
            local k = term.getkey(delay - (sys.millis() - t0))
            if k == "up" and dy == 0 then dx, dy = 0, -1
            elseif k == "down" and dy == 0 then dx, dy = 0, 1
            elseif k == "left" and dx == 0 then dx, dy = -1, 0
            elseif k == "right" and dx == 0 then dx, dy = 1, 0
            elseif k == "q" or k == "esc" then
                term.alt_screen(false)
                term.cursor(true)
                return
            end
        end
        local head = { x = body[1].x + dx, y = body[1].y + dy }
        local dead = head.x < 1 or head.x > W or head.y < 1 or head.y > H
        for _, p in ipairs(body) do dead = dead or (p.x == head.x and p.y == head.y) end
        if dead then break end
        cell(body[1], "o", "green")
        table.insert(body, 1, head)
        cell(head, "@", "bright_green")
        if head.x == food.x and head.y == food.y then
            score = score + 1
            delay = math.max(60, delay - 6)
            place()
            cell(food, "*", "bright_red")
        else
            cell(table.remove(body), " ", "default")
        end
    end
    term.move(W // 2 - 4, H // 2 + 2)
    term.color("bright_white", "red")
    term.write(" КІНЕЦЬ: " .. score .. " ")
    term.reset()
    term.getkey(1500)
    term.getkey()
    term.alt_screen(false)
    term.cursor(true)
    state.best = math.max(state.best or 0, score)
end

local function colors()
    term.clear()
    title("Кольори")
    for _, c in ipairs({ "red", "green", "yellow", "blue", "magenta", "cyan", "white" }) do
        term.color(c)
        term.write(c .. " ")
        term.color("bright_" .. c)
        term.write("bright ")
    end
    term.reset()
    print("\n")
    for i = 0, 23 do
        term.color(nil, 232 + i)
        term.write("  ")
    end
    term.reset()
    print()
    for i = 0, 35 do
        local h = i / 36 * 6
        local f = h - math.floor(h)
        local t = ({ { 1, f, 0 }, { 1 - f, 1, 0 }, { 0, 1, f }, { 0, 1 - f, 1 }, { f, 0, 1 }, { 1, 0, 1 - f } })[math.floor(h) + 1]
        term.color(nil, (math.floor(t[1] * 255) << 16) | (math.floor(t[2] * 255) << 8) | math.floor(t[3] * 255))
        term.write(" ")
    end
    term.reset()
    print()
    term.style("bold") term.write("bold ") term.reset()
    term.style("underline") term.write("underline ") term.reset()
    term.style("reverse") term.write("reverse") term.reset()
    print("\n")
    term.readline("Enter — назад")
end

state = state or {}
math.randomseed(sys.millis())
while true do
    local best = state.best and ("  (рекорд " .. state.best .. ")") or ""
    local i = menu("Консольне демо nilka", { "Вгадай число", "Змійка" .. best, "Кольори", "Вихід" })
    if i == 1 then guess()
    elseif i == 2 then snake()
    elseif i == 3 then colors()
    else break end
end
term.clear()
