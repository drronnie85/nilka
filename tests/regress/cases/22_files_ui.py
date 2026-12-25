"""Файли на екрані: нова папка, нове ім'я, видалення, чужі й системні файли, «Недавні», «Для розробки»."""
import time

BOARDS = ("knob", "lilka")
VARIANTS = ("edit", "recent", "dev")


def run(t, part):
    t.lua("screensaver.wake(600)")
    {"edit": edit, "recent": recent, "dev": dev}[part](t)


def edit(t):
    work = t.path("/home/nilka/work")
    t.write("/home/nilka/work/one.txt", "one")
    t.lua('users.add("bob")')
    t.lua('ui.open("files", "/home/nilka/work/")')
    t.see("one")
    t.open("New folder")
    t.enter("docs")
    t.wait(lambda: (work / "docs").is_dir(), "папку створено")
    t.see("docs")

    t.menu("one")
    t.shot("details")
    t.open("Rename")
    t.enter("x")
    t.wait(lambda: not (work / "one.txt").exists(), "перейменовано")
    new = [p.name for p in work.iterdir() if p.is_file()]
    t.check(len(new) == 1 and "x" in new[0], f"нове ім'я: {new}")
    t.equal((work / new[0]).read_text(), "one")
    time.sleep(0.5)
    if "one" not in t.screen():
        t.back()
    t.see("one")

    # Видалення питає; папка — разом з усім усередині
    t.write("/home/nilka/work/docs/a/b.txt", "1")
    t.menu("docs")
    t.open("Delete")
    t.answer(False)
    t.check((work / "docs/a/b.txt").exists(), "«Ні» нічого не стирає")
    t.open("Delete")
    t.answer()
    t.wait(lambda: not (work / "docs").exists(), "папку стерто")

    # Хто не адміністратор, у /etc нічого не створить (nilka має sudo, тому спершу забрати)
    t.lua('ui.open("files", "/etc/")')
    t.find("passwd")
    t.sh.sudo("usermod -rG sudo nilka")
    t.hasnt(t.sh.run("id"), "sudo")
    t.open("New folder")
    t.enter("hack")
    time.sleep(1)
    t.check(not t.path("/sd/etc/hack").exists(), "/etc лишається лише для root")


def recent(t):
    t.write("/home/nilka/one.txt", "first text")
    t.write("/home/nilka/two.txt", "second text")
    for n in ("one", "two"):
        t.lua(f'ui.open("files", "/home/nilka/{n}.txt")')
        t.see("first|second")
        t.back()
    t.lua('ui.open("files")')
    t.see("Recent")
    t.items()
    t.open("Recent")
    got = [s for s in t.items() if "txt" in s]
    t.equal(got, ["two.txt", "one.txt"], "найновіший — перший")
    t.open(r"one\.txt")
    t.see("first text")
    t.back()
    got = [s for s in t.items() if "txt" in s]
    t.equal(got, ["one.txt", "two.txt"], "відкритий піднявся")
    t.path("/home/nilka/two.txt").unlink()
    t.open("Clear list")
    t.see("Nothing yet")


def dev(t):
    """Позначку «Для розробки» ставить лише згода."""
    t.path("/home/nilka/dev").mkdir()
    t.lua('ui.open("files", "/home/nilka/")')
    t.menu("^dev")
    t.open("For development")
    t.answer(False)
    t.see("^off$")
    t.open("For development")
    t.answer()
    t.see("^on$")
