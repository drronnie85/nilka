"""Копія й скидання з екрана, у консолі з журналом: створити, відновити (з перезапуском), скинути."""
import time

BOARDS = ("knob", "lilka", "cardputer")
VARIANTS = ("restore", "reset")


def section(t):
    t.lua("screensaver.wake(600)")
    for p in ("Settings", "Device", "Backup"):
        t.open(p)


def telnet_on(t):
    with open(t.work / "nilka_prefs.txt", "a", encoding="utf-8") as f:
        f.write("telnet\tenabled\t1\n")


def rebooting(t, name, path, value):
    """Дочекатися кінця роботи; перед перезапуском — напис і пауза."""
    end = time.time() + 60
    while t.read(path) != value and time.time() < end:
        time.sleep(0.2)
    time.sleep(3)
    t.shot(name)
    t.check(t.alive(), "перезапуск без паузи")
    t.exited(60)


def run(t, part):
    t.write("/home/nilka/a.txt", "1")
    t.write("/sd/music.mp3", "music")
    section(t)
    if part == "restore":
        t.open("Create")
        end = time.time() + 30
        while not (zips := [p.name for p in t.path("/sd/backup").glob("*.zip")]) and time.time() < end:
            time.sleep(0.5)
        time.sleep(4)  # перевірка архіву
        t.shot("backup")
        t.sim("tap 180 180") if t.board == "knob" else t.key("a")  # журнал лишається, доки не закриють
        t.see("Create")
        t.equal(len(zips), 1)
        t.write("/home/nilka/a.txt", "2")
        t.write("/home/nilka/b.txt", "new")
        t.open("^.?.?.?Restore")
        t.open(r"nilka-.*zip|nilka-")
        t.see("Restore from backup")
        t.shot("ask")
        t.answer(False)
        t.equal(t.read("/home/nilka/a.txt"), "2", "«Ні» — нічого")
        t.open("^.?.?.?Restore")
        t.open("nilka-")
        t.answer(True)
        rebooting(t, "restored", "/home/nilka/a.txt", "1")
        t.start()
        t.equal(t.read("/home/nilka/a.txt"), "1")
        t.equal(t.read("/home/nilka/b.txt"), None)
    else:
        t.open("Factory reset")
        t.open("Keep WiFi")
        t.answer(False)
        t.equal(t.read("/home/nilka/a.txt"), "1", "«Ні» — нічого")
        t.open("Keep WiFi")
        t.answer(True)
        rebooting(t, "reset", "/home/nilka/a.txt", None)
        t.equal(t.read("/home/nilka/a.txt"), None)
        telnet_on(t)
        t.start()
    t.equal(t.read("/sd/music.mp3"), "music")
    t.see("Apps")
