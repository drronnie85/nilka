"""Стіл: тека, запуск ярлика, перенести в теку, нове ім'я, прибрати."""
BOARDS = ("knob", "lilka")

HOME = "/home/nilka/desktop"


def run(t):
    t.lua("screensaver.wake(600)")
    names = lambda d="": sorted(p.name for p in t.path(HOME + d).iterdir()) if t.path(HOME + d).exists() else []
    t.write("/home/nilka/hello.lua", 'nilka.need_gui() ui.alert("Привіт", "зі столу")')

    # Нова тека
    t.menu("Apps")
    t.open("New folder")
    t.enter("tools")
    t.see("tools")
    t.has(" ".join(names()), "tools")

    # Ярлик на файл із командного рядка й запуск зі столу
    t.write(HOME + "/hello.link", "/home/nilka/hello.lua\n")
    t.restart()
    t.lua("screensaver.wake(600)")
    t.open("hello")
    t.see("зі столу")
    t.shot("alert")
    t.open("^OK$")
    t.gone("зі столу")

    # Перенести в теку й назад
    t.menu("hello")
    t.open("To folder")
    t.open("tools")
    t.wait(lambda: "hello.link" in names("/tools"), "ярлик у теці")
    t.hasnt(" ".join(names()), "hello.link")
    t.open("tools")
    t.open("hello")
    t.see("зі столу")
    t.open("^OK$")
    t.gone("зі столу")
    t.menu("hello")
    t.open("To folder")
    t.open("Desktop")
    t.wait(lambda: "hello.link" in names(), "ярлик знову на столі")
    t.back()

    # Нове ім'я, прибрати: вміст повертається на стіл
    t.menu("hello")
    t.open("To folder")
    t.open("tools")
    t.wait(lambda: "hello.link" in names("/tools"), "ярлик у теці")
    t.menu("tools")
    t.open("Rename")
    t.enter("2")
    t.see("tools2")
    t.has(" ".join(names()), "tools2")
    t.menu("tools2")
    t.open("Remove")
    t.answer()
    t.wait(lambda: "hello.link" in names() and "tools2" not in names(), "теку прибрано, ярлик на столі")

    # Прибрати ярлик: сам файл лишається
    t.menu("hello")
    t.open("Remove")
    t.answer()
    t.wait(lambda: "hello.link" not in names(), "ярлик прибрано")
    t.check(t.read("/home/nilka/hello.lua"), "файл лишився")
    t.hasnt(t.sh.run("dmesg"), "stack traceback")
