"""Файли: «Недавні» пам'ятає відкрите, без програм і повторів; екрани відкриваються."""

RECENT = "/home/nilka/.config/nilka/recent"


def run(t):
    t.write("/home/nilka/one.txt", "one")
    t.write("/home/nilka/two.txt", "two")
    t.lua("""
screensaver.wake(60)
for _, f in ipairs{"one", "two", "one"} do ui.open("files", "/home/nilka/" .. f .. ".txt") sys.sleep(400) ui.inject("key", "b") sys.sleep(300) end
ui.open("files", "/rom/bin/man.lua") sys.sleep(500) ui.inject("key", "b") sys.sleep(300)
ui.open("files") sys.sleep(700) os.execute("screenshot /tmp/files.png >/dev/null")
ui.inject("key", "down") ui.inject("key", "a") sys.sleep(700) os.execute("screenshot /tmp/recent.png >/dev/null")
ui.inject("key", "b") ui.inject("key", "b")
""", 25)
    t.equal((t.read(RECENT) or "").split(), ["/home/nilka/one.txt", "/home/nilka/two.txt"], "недавні")
    t.check(t.path("/tmp/recent.png").stat().st_size > 1000, "знімок екрана")
