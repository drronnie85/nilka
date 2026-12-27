"""Cardputer: приховані теки стола закриваються заради пам'яті й відкриваються знову на тому ж пункті."""
import time

BOARDS = ("cardputer",)
HOME = "/home/nilka/desktop"


def run(t):
    t.lua("screensaver.wake(600)")
    for n in ("one", "two", "three", "four"):
        t.write(f"/home/nilka/{n}.lua", 'nilka.need_gui() ui.alert("Hi", "from the desk")')
        t.write(f"{HOME}/outer/{'' if n == 'four' else 'inner/'}{n}.link", f"/home/nilka/{n}.lua\n")
    t.restart()
    t.lua("screensaver.wake(600)")
    t.open("outer")
    t.open("inner")
    t.open("three")
    t.see("from the desk")
    time.sleep(1)  # теки вже закрито
    t.open("^OK$")
    t.gone("from the desk")
    t.see("^three$")  # внутрішня тека, той самий пункт
    t.key("a")
    t.see("from the desk")
    time.sleep(1)
    t.open("^OK$")
    t.see("^three$")
    t.key("b")
    t.see("^four$")  # зовнішня
    t.open("four")
    t.see("from the desk")
    time.sleep(1)
    t.open("^OK$")
    t.see("^four$")
    t.key("b")
    t.see("^outer$")  # корінь
    t.gone("^four$")
    # Додому із самої глибини: теки забуто
    t.open("outer")
    t.open("inner")
    t.open("two")
    t.see("from the desk")
    time.sleep(1)
    t.lua('ui.inject("gesture", "bottom_to_top")')
    t.see("^outer$")
    t.gone("^(two|four)$")
