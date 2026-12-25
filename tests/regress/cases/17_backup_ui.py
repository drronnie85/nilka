"""Копія й скидання з екрана: створити, відновити (з перезапуском), скинути."""
BOARDS = ("knob", "lilka")
VARIANTS = ("restore", "reset")


def section(t):
    t.lua("screensaver.wake(600)")
    for p in ("Settings", "Device", "Backup"):
        t.open(p)


def telnet_on(t):
    with open(t.work / "nilka_prefs.txt", "a", encoding="utf-8") as f:
        f.write("telnet\tenabled\t1\n")


def run(t, part):
    t.write("/home/nilka/a.txt", "1")
    t.write("/sd/music.mp3", "music")
    section(t)
    if part == "restore":
        t.open("Create")
        t.see("Backup created", 30)
        zips = [p.name for p in t.path("/sd/backup").glob("*.zip")]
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
        t.exited(60)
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
        t.exited(60)
        t.equal(t.read("/home/nilka/a.txt"), None)
        telnet_on(t)
        t.start()
    t.equal(t.read("/sd/music.mp3"), "music")
    t.see("Apps")
