"""Параметри: кожен пункт відкривається й закривається без помилок Lua."""
import re
import time

BOARDS = ("knob", "lilka")
VARIANTS = ("Connections", "Apps", "Apps/Servers", "Screen & sound", "Screen & sound/Status bar", "Screen & sound/Screensaver",
            "Screen & sound/Wallpaper", "Screen & sound/Extra", "Device", "Device/Controls", "Device/Storage", "Device/GPIO", "Device/About")
# Діють одразу (стирають, перезавантажують, вимикають потрібне тесту) — мають свої сценарії або лише пристрій
GONE = ("After", "Preview")
SKIP = r"^(Back|Create|Restore|Factory reset|Telnet|SSH|FTP|Web|Log out|Format|Eject|USB|Language|Permissions|Reset)"


def run(t, path):
    t.lua("screensaver.wake(600)")
    t.open("Settings")
    for part in path.split("/"):
        t.open(part + "$" if t.board == "knob" else "^" + part + "$")
        time.sleep(0.5)
    title = t.title()
    for item in t.items():
        if item in GONE and item not in t.items():  # попередній вибір («Немає») його прибрав
            continue
        if re.search(SKIP, item):
            continue
        t.open(re.escape(item) if t.board == "knob" else "^" + re.escape(item) + "$")
        time.sleep(0.7)
        if t.title() == title:  # перемикач; повзунок — ще раз, щоб вийти з правки
            if "%" in t.selected():
                t.sim("tap 180 180") if t.board == "knob" else t.key("a")
                time.sleep(0.4)
            continue
        for _ in range(25):  # у полі вводу «назад» на Лілці спершу стирає текст
            t.back()
            if t.title() == title:
                break
        t.check(t.title() == title, f"{path} / {item}: «назад» не повертає в {title!r}:\n{t.screen()}")
