#!/usr/bin/env python3
"""Довга робота плати без PSRAM (Cardputer): екрани, термінал, файли, мережа — по колу; після кожної дії — пам'ять у спокої.

    python tests/regress/soak_lite.py COM11 --minutes 30

soak.py тут не годиться: він веде екран скриптом Lua, а другий стан Lua поруч із застосунком не вміщається. Екраном
керує вбудована команда `uitest play` (u d a b — клавіші, . — 2 с, @текст@ — набрати). Журнал — build/soak_lite.csv.
"""
import argparse
import re
import sys
import time

import device

APPS = ["about", "bluetooth", "extension", "packages", "permissions", "services", "sound", "statusbar", "wallpaper", "wifi"]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("port")
    ap.add_argument("--minutes", type=float, default=30)
    a = ap.parse_args()
    con = device.Console(a.port)

    def play(keys, what=""):
        con.root(f"uitest play {keys} {what}", 5)
        time.sleep(2 * len(re.sub("@[^@]*@", "@", keys)) + 2.5)

    def mem():
        f = re.search(r"RAM\s+[\d.]+ KB\s+([\d.]+) KB\s+([\d.]+) KB\s+([\d.]+) KB", con.root("free", 10))
        return tuple(float(x) for x in f.groups()) if f else None

    def boots():
        r = con.root("uptime", 10)
        return r

    actions = [(f"app:{n}", lambda n=n: play("dd.bb", f"/rom/apps/{n}/{n}.lua")) for n in APPS]
    actions += [
        ("files", lambda: play("ddda.dabbb", "open:files")),
        ("terminal", lambda: play(".@ls_-l_/rom/bin~@.@free~@.b", "open:terminal")),
        ("settings", lambda: play("uuudddda.daa.bbbbu")),
        ("shot", lambda: con.root("screenshot /tmp/s.png; rm /tmp/s.png", 20)),
        ("shell", lambda: con.root("find /rom -name '*.lua' | wc -l; ls -l /rom/bin | sort | tail -n 2; sha256sum /rom/bin/pkg.lua", 60)),
        ("https", lambda: con.root("pkg update", 90)),
        ("no memory", lambda: con.root("lua -e 'local t={} while true do t[#t+1]=crypto.base64_encode((\"x\"):rep(6000)) end'", 30)),
        ("wifi off/on", lambda: (con.root("wifi off", 20), time.sleep(2), con.root("wifi on", 20), time.sleep(8))),
    ]
    end = time.time() + a.minutes * 60
    first, bad, n, rnd = {}, 0, 0, 0
    with open("build/soak_lite.csv", "w", encoding="utf-8") as log:
        while time.time() < end:
            rnd += 1
            for name, fn in actions:
                try:
                    fn()
                    m = mem()
                except Exception as e:  # noqa: BLE001 — обрив консолі = перезапуск або зависання
                    print(f"!! {name}: {str(e)[-200:]}")
                    return 1
                n += 1
                if not m:
                    bad += 1
                    print(f"!! {name}: `free` не відповів")
                    continue
                first.setdefault(name, m)
                log.write(f"{time.time():.0f},{rnd},{name},{m[0]},{m[1]},{m[2]}\n")
                log.flush()
            print(f"коло {rnd}: вільно {m[0]} КБ, найменше {m[1]}, блок {m[2]}; {boots()[:60]}", flush=True)
    crash = con.root("cat /var/log/crash.log | tail -n 3", 10)
    print(f"{n} дій, {bad} без відповіді; crash.log: {crash[-200:]}")
    return 0


sys.exit(main())
