"""Тема й мова: перемикаються на місці, свої в кожного користувача, переживають перезапуск."""
BOARDS = ("knob", "lilka", "cardputer")


def run(t):
    t.lua("screensaver.wake(600)")
    for p in ("Settings", "Device", "Language"):
        t.open(p)
    t.open("Українська")
    t.see("^Мова$")
    t.back()
    t.see("Мова|Користувачі|Пристрій")
    t.back()
    t.see("Екран|Застосунки|Зв")
    t.open("Екран")
    t.open("Тема")
    t.open("Світла|Light")
    t.wait(lambda: t.lua("print(ui.language())") == "uk", "мова uk")
    import time
    time.sleep(1.5)
    t.shot("light")
    raw = (t.work / "light.bmp").read_bytes()
    px = raw[54:]
    t.check(sum(px) / len(px) > 128, "світла тема справді світла")
    t.restart()
    t.see("Застосунки|Параметри")
    t.sh.sudo("pkg install -f " + t.package("mn", 'return { name="mn", version="1.0" }', {"/man/uk/mn.md": "# mn\n\nукраїнською\n", "/man/en/mn.md": "# mn\n\nin English\n"}))
    t.has(t.sh.run("man mn"), "українською", "man мовою системи")
    t.lua('users.add("bob") users.set_password("bob", "bob") users.set_auto_login("bob")')
    t.restart()
    t.see("Apps|Settings")
    # З оболонки: команда не має запускати себе без кінця й вішати інтерфейс
    t.lua('ui.set_theme("dark")')
    t.see("Apps|Settings")
    t.lua('ui.set_theme("light")')
    time.sleep(1)
    t.see("Apps|Settings")
