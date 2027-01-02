"""Довге меню: об'єкти екрана є лише в рядків поруч, а тексти, вибір, зміни, видалення й перенесення — як у звичайному."""
import time

BOARDS = ("knob", "lilka", "cardputer", "tdeck")

APP = """local out = {}
local function log(...) out[#out + 1] = table.concat({...}, " ") end
local function save() local f = io.open("/tmp/menu.txt", "w") f:write(table.concat(out, "\\n"), "\\n") f:close() end
local m = ui.Menu("Long")
m:add("home", "First", function() log("first") save() end)
m:separator("Group")
m:slider("sun", "Level", {min = 0, max = 100, step = 5, value = 40, unit = "%"}, function(m, i, v) log("level", i, v) save() end)
for i = 1, 60 do
  m:add("file", "Item " .. i, i % 2 == 0 and i * 7 or nil, function(m, k) log("item", k) m:set_value(k, "hit") save() end)
end
m:separator()
m:add("ok", "Last one", function(m) return true end)

-- таблиця пункту: є лише на запит, своє в ній лишається
local a = m:get(5)
log("get", a.text, tostring(a.value), type(a.fn), a == m:get(5) and "same" or "other")
a.mine = "kept"
m:set(5, {text = "Renamed"})
log("set", m:get(5).text, m:get(5).value, m:get(5).mine)
m:set(6, {value = "x\\ty"}) m:set(6, {text = "Third"}) -- значення не губиться
log("six", m:get(6).text, (m:get(6).value:gsub("\\t", "|")))
m:set(7, {own = 1}) log("own", m:get(7).own)
m:set_value(7, nil) log("none", tostring(m:get(7).value))
log("sep", tostring(m:get(2).sep), tostring(pcall(m.set, m, 2, {text = "x"})), tostring(m:get(999)), m:count())
m:remove(8) m:remove(8) -- Item 5 і 6
log("removed", m:get(8).text, m:count())
save()
m.on_menu = function(m, i) m:move(i) end
m.on_move = function(m, from, to) log("move", from, to) save() end
m:show()
log("closed") save()
"""


def run(t):
    t.lua("screensaver.wake(600)")
    t.write("/home/nilka/long.lua", APP)
    t.lua('ui.launch("/home/nilka/long.lua")')
    t.see("First")
    t.wait(lambda: "removed" in (t.read("/tmp/menu.txt") or ""), "скрипт записав перевірки")
    t.equal(t.read("/tmp/menu.txt").split("\n")[:8],
            ["get Item 2 14 function same", "set Renamed 14 kept", "six Third x|y", "own 1", "none nil",
             "sep true false nil 65", "removed Item 7 63", ""], "поля пунктів")
    step = (lambda n: t.sim(f"enc {n}")) if t.board == "knob" else (lambda n: [t.key("down" if n > 0 else "up") for _ in range(abs(n))])

    def go(name):  # крутити вниз, доки не вибрано
        for _ in range(40):
            if name in t.selected().split("\n"):
                return
            step(1)
            time.sleep(0.25)
        raise AssertionError(f"не дійшли до {name}: {t.selected()!r}")

    go("Renamed")
    t.see("^14$")
    go("Third")
    go("Item 9")
    t.key("a") if t.board != "knob" else t.sim("tap 180 180")
    t.see("^hit$")
    t.has(t.read("/tmp/menu.txt"), "item 10$", "натиснуто Item 9")
    # Перенесення: пункт з поля зору не губиться, колбек іде за ним
    t.menu("Item 9")
    step(2)
    time.sleep(0.5)
    t.has(t.read("/tmp/menu.txt"), "move 10 11\nmove 11 12", "перенесено на два нижче")
    t.key("a") if t.board != "knob" else t.sim("tap 180 180")
    time.sleep(0.6)
    step(-2)
    time.sleep(0.6)
    t.has(t.selected(), "(?m)^Item 10$", "на його місці — наступний")
    # До кінця й назад: рядки зникають і з'являються, вибраний завжди на екрані
    for _ in range(40):
        t.key("right") if t.board != "knob" else t.sim("enc 1; wait 70; enc 1; wait 70; enc 1; wait 300")
        if "Last one" in t.selected():
            break
        t.wait(t.selected, "вибраний видно дорогою вниз")  # посеред прокрутки може бути ще за краєм
    t.has(t.selected(), "(?m)^Last one$", "останній")
    for _ in range(70):
        t.key("left") if t.board != "knob" else t.sim("enc -1; wait 400")
        if "Back" in t.selected() or "Назад" in t.selected():
            break
    step(2)
    time.sleep(0.6)
    t.has(t.screen(), "Level", "знову початок")
    if t.board == "tdeck":  # дотики: список їде під пальцем, тап влучає в рядок, якого щойно не було
        t.sim("drag 160 200 160 60")
        time.sleep(1)
        name = next(a for a in t.labels() if a[4].startswith("Item ") and a[1] > 90)
        t.sim(f"tap {name[0] + 5} {name[1] + 5}")
        time.sleep(0.5)
        t.has(t.selected(), "(?m)^" + name[4] + "$", "дотик вибрав рядок під пальцем")
        t.see("^hit$")
    t.back()
    t.wait(lambda: "closed" in t.read("/tmp/menu.txt"), "меню закрилось")
