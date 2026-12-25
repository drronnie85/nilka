"""Стіл: «Додати…» — віджет, застосунок, тека; скидання стола."""
BOARDS = ("knob", "lilka")

HOME = "/home/nilka/desktop"


def run(t):
    t.lua("screensaver.wake(600)")
    names = lambda d="": sorted(p.name for p in t.path(HOME + d).iterdir()) if t.path(HOME + d).exists() else []

    # «Додати…» віджет
    t.menu("Apps")
    t.open(r"Add\.\.\.")
    t.see("Widgets")
    before = len(names())
    t.open("System")
    t.wait(lambda: len(names()) > before, "віджет додано")
    t.shot("widget")

    t.menu("Apps")
    t.open("Reset desktop")
    t.answer()
    t.wait(lambda: not any("ystem" in n for n in names()), "стіл скинуто")
    t.see("Apps")
    t.hasnt(t.sh.run("dmesg"), "stack traceback")
