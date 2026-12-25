"""Дозволи на екрані: питання, відмова, «Запам'ятати», Параметри, оновлення пакета, чужі дані."""
BOARDS = ("knob", "lilka")

APP = """-- @name pf
-- @permission files %s
local f = io.open("/home/nilka/data.txt")
sys.log("PF%s " .. tostring(f and f:read("a")))
"""
INSTALL = 'return { name="pf", version="%s", main="pf.lua", desktop=true }'
NAME = "/usr/apps/pf/pf.lua"


def run(t):
    sh = t.sh
    t.write("/home/nilka/data.txt", "42")
    sh.sudo("pkg install -f " + t.package("pf", INSTALL % "1.0", {"pf.lua": APP % ("read data", "1")}))
    log = lambda: "\n".join(s for s in sh.run("dmesg").split("\n") if "PF" in s)
    start = lambda: t.lua(f'screensaver.wake(600) ui.launch("{NAME}", "x")')

    start()
    t.shot("ask")
    t.answer(False)
    t.wait(lambda: "PF1 nil" in log(), "відмова: застосунок працює без файлів")
    start()
    t.answer(True)
    t.wait(lambda: "PF1 42" in log(), "дозволено")
    t.see(".")
    # Без «Запам'ятати» — питає знову
    start()
    t.see("^(Yes|Так)$")
    t.answer(False)

    # Параметри → Дозволи
    time_ = __import__("time")
    time_.sleep(0.5)
    for p in ("Settings", "Apps", "Permissions", "pf"):
        t.open(p)
    t.open("(?i)files")
    t.open("^Allow")
    t.see("allowed")
    t.shot("perm")
    sh.run("dmesg -c")
    t.has(sh.run("perm pf"), "allow")
    sh.sudo("pkg install -f " + t.package("pf", INSTALL % "1.1", {"pf.lua": APP % ("read data", "2")}))
    start()
    t.wait(lambda: "PF2 42" in log(), "оновлений пакет не питає знову")

    # Нове оголошення: про нього питає, старе лишається
    sh.run("perm deny pf files")
    start()
    t.wait(lambda: "PF2 nil" in log(), "заборонено — і не питає")
    sh.sudo("pkg remove pf")
    t.hasnt(sh.run("perm"), "pf", "видалення пакета стирає відповіді")
