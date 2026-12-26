"""Дозволи скрипта: відмова, «запам'ятати», змінений файл, папка для розробки."""

SCRIPT = 'local f = io.open("/home/nilka/data.txt") print(f and "READ " .. f:read("a") or "REFUSED") -- %s\n'
ASK = r"\[[^\n]*\][^\n]*$|\? ?$"


def asks(t, path):
    """Чи питає скрипт (відповідаємо «ні», тож нічого не зберігається)."""
    out = t.sh.run(f"lua {path} < /dev/null")
    return "READ" not in out


def run(t):
    sh = t.sh
    t.write("/home/nilka/data.txt", "42")
    t.write("/home/nilka/work/a.lua", SCRIPT % 1)
    path = "/home/nilka/work/a.lua"
    t.check(asks(t, path), "без дозволу файл не читається")
    sh.run(f"perm allow {path} files")
    t.has(sh.run(f"lua {path}"), "READ 42", "дозволено")

    t.write(path, SCRIPT % 2)
    t.check(asks(t, path), "змінений скрипт питає знову")

    t.equal(sh.run("perm dev /home/nilka/work"), "", "perm dev")
    t.has(sh.run("perm dev"), "/home/nilka/work")
    sh.run(f"perm allow {path} files")
    t.write(path, SCRIPT % 3)
    t.has(sh.run(f"lua {path}"), "READ 42", "папка для розробки: зміна файлу не скидає дозволу")
    t.write("/home/nilka/work/new.lua", SCRIPT % 4)
    t.check(asks(t, "/home/nilka/work/new.lua"), "новий скрипт у папці для розробки дозволу ще не має")
    t.equal(sh.run("perm dev /home/nilka/work off"), "")
    t.check(asks(t, path), "папку прибрано — дозволи звідти не діють")

    for bad in ("/home/nilka", "/home/nilka/appdata", "/sd", "/home/nilka/nothing"):
        t.has(sh.run(f"perm dev {bad}"), r"only a folder|no such folder", bad)

    # Застосунок не може довірити собі сам і не пише чужих скриптів навіть із files
    t.write("/home/nilka/work/evil.lua", 'print(pcall(perm.trust, "/home/nilka/work", true))\n'
            'print("W", io.open("/home/nilka/work/a.lua", "w"))\n')
    sh.run("perm allow /home/nilka/work/evil.lua files")
    out = sh.run("lua /home/nilka/work/evil.lua")
    t.has(out, "false")
    t.hasnt(out, r"W\s+file")
    t.equal(sh.run("perm dev"), "")
    t.equal(t.read(path), SCRIPT % 3, "чужий скрипт цілий")

    # Байткод Lua не перевіряє — зламаний псує пам'ять і обходить дозволи: головний скрипт, #!, require — лише текст
    t.write("/home/nilka/work/bin.lua", b"\x1bLuaT\x00")
    t.has(sh.run("lua /home/nilka/work/bin.lua"), "binary chunk", "байткод не запускається")
    t.write("/home/nilka/work/bin2.lua", b"#!/bin/lua\n\x1bLuaT\x00")
    t.has(sh.run("lua /home/nilka/work/bin2.lua"), "binary chunk", "байткод після #! — теж ні")
    t.write("/home/nilka/work/req.lua", 'print(pcall(require, "bin"))\n')
    t.has(sh.run("lua /home/nilka/work/req.lua"), "binary chunk", "require")
