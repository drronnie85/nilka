"""Вбудовані віджети одного хоста — в одному стані Lua; віджет користувача — у своєму; kill не лишає хост без віджетів."""
import re

MINE = """-- @name Mine
-- @type applet
info, onoff = "mine", nil -- глобальні чужого віджета не видно вбудованим
local app = _G["nil" .. "ka"] -- на пристрої каркас замінює слово на ім'я користувача
function app.draw() display.clear() display.text("M", 0, 0, 0xFFFFFF, 14) end
"""


def lua_procs(t):
    return re.findall(r"(?m)^\S+\s+(\d+)\s.*?(lua \((?:statusbar|widgets)\)|\S*applets/\S+\.lua|\S*/rom/share/\S+\.lua)", t.sh.run("ps"))


def names(t):
    return [n for _, n in lua_procs(t)]


def run(t):
    t.write("/home/nilka/.local/share/applets/mine.lua", MINE)
    t.lua('statusbar.set_layout{left = {"wifi", "memory"}, center = {"clock"}, right = {"battery", "mine", "psram"}}')
    t.wait(lambda: "lua (statusbar)" in names(t), "спільний стан статусбару")
    t.wait(lambda: any("mine.lua" in n for n in names(t)), "віджет користувача — окремий процес")
    t.equal(names(t).count("lua (statusbar)"), 1, "стан один")
    t.hasnt("\n".join(names(t)), "/rom/share/", "вбудовані окремих станів не мають")

    # Рядки Параметрів: значення на місці, стан теж один
    t.lua('ui.open("desktop", "/rom/share/settings/Device")')
    t.see("Name|Назва|Ім'я")
    t.wait(lambda: 1 <= names(t).count("lua (widgets)") <= 2, "спільний стан рядків (стіл і тека на ньому — різні хости)")
    t.hasnt("\n".join(names(t)), "/rom/share/")

    # kill спільного стану: віджети повертаються самі
    pid = next(p for p, n in lua_procs(t) if n == "lua (statusbar)")
    t.sh.sudo(f"kill {pid}")
    t.wait(lambda: pid not in [p for p, _ in lua_procs(t)], "старий стан закрито", 15)
    t.wait(lambda: "lua (statusbar)" in names(t), "новий стан", 40)
    t.lua('ui.set_theme("light")')  # хости перезапускаються
    t.wait(lambda: names(t).count("lua (statusbar)") == 1, "після зміни теми", 15)
