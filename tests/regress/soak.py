#!/usr/bin/env python3
"""Довга робота Knob під навантаженням: екрани, застосунки, файли, копії, мережа — по колу; після кожної дії — пам'ять.

    python tests/regress/soak.py COM5 --minutes 60
    python tests/regress/soak.py COM5 --leak 5 [--only app]   # кожна дія 5 разів поспіль: скільки байтів губить один раз

Шукає витоки (пам'ять після тієї самої дії поступово меншає) і перезавантаження. Від тимчасового користувача regt,
як device.py; журнал — build/regress-knob/soak.csv.
"""
import argparse
import collections
import re
import subprocess
import sys
import time

import run
import device
from run import Fail

APPS = ["about", "statusbar", "sound", "wallpaper", "bluetooth", "extension", "services", "wifi", "packages", "permissions"]


def actions(d, i):
    """(назва, що зробити) по колу."""
    con = d.con
    app = APPS[i % len(APPS)]

    def launch():
        d.lua(f'ui.launch("/rom/apps/{app}/{app}.lua") sys.sleep(1500) for k = 1, 6 do ui.inject("rotate", 1) sys.sleep(120) end')

    def files():
        d.lua('ui.open("files", "/rom/bin/") sys.sleep(900) for k = 1, 10 do ui.inject("rotate", 1) sys.sleep(100) end '
              'ui.open("text", "/rom/share/doc/shell/files.md") sys.sleep(900) for k = 1, 10 do ui.inject("rotate", 1) sys.sleep(100) end')

    def settings():
        d.lua('ui.open("desktop", "/rom/share/settings") sys.sleep(900) for k = 1, 4 do ui.inject("rotate", 1) sys.sleep(150) end '
              'ui.inject("key", "a") sys.sleep(1200) for k = 1, 8 do ui.inject("rotate", 1) sys.sleep(120) end')

    def shell():
        con.root("find / -name '*.lua' | wc -l; grep -c '(a|b)+' /rom/share/doc/shell/*.md; "
                 "tar -czf /tmp/s.tgz /rom/bin; tar -tzf /tmp/s.tgz | wc -l; rm /tmp/s.tgz", 90)

    def backup():
        con.root("backup -q /sd/backup/soak.zip; rm /sd/backup/soak.zip", 120)

    def shot():
        con.root("screenshot /tmp/s.png; rm /tmp/s.png", 30)

    def look():
        d.lua('ui.set_theme("light") sys.sleep(2500) ui.set_language("uk") sys.sleep(700) ui.set_language("en") ui.set_theme("dark") sys.sleep(2500)')

    def ssh():
        for _ in range(3):
            r = subprocess.run(["ssh", *d.ssh_opts, f"{device.USER}@{d.ip}", "ls -la /rom/bin | wc -l; free"], capture_output=True, timeout=40)
            if r.returncode:
                raise Fail("ssh: " + r.stderr.decode("utf-8", "replace")[-300:])

    def scripts():
        con.root("for i in 1 2 3 4 5 6 7 8; do lua -e 'local t = {} for i = 1, 20000 do t[i] = i .. \"x\" end' ; done", 60)

    def pkg():
        name = ("theme-starwars", "asteroids", "theme-it", "climate")[i % 4]
        d.write(f"/sd/{name}.zip", newest(name).read_bytes())
        out = con.root(f"pkg install -f /sd/{name}.zip && pkg purge -f {name}; rm -f /sd/{name}.zip", 90)
        if "error" in out.lower() or "fail" in out.lower():
            raise Fail("pkg: " + out[-400:])

    return [("pkg", pkg), ("app " + app, launch), ("files", files), ("settings", settings), ("shell", shell), ("backup", backup), ("shot", shot),
            ("look", look), ("ssh", ssh), ("scripts", scripts)]


def newest(name):
    found = [p for p in (run.ROOT.parent / "nilka_pkgs/pkgs").glob(name + "-*.zip")]
    return max(found, key=lambda p: [int(x) for x in re.findall(r"\d+", p.stem[len(name):])])


def memory(con):
    rows = re.findall(r"(?m)^(RAM|PSRAM)\s+\S+ \S+\s+(\S+) (\S+)\s+(\S+) (\S+)\s+(\S+) (\S+)", con.root("free"))
    kb = lambda v, u: float(v) * (1024 if u == "MB" else 1)
    return [kb(r[i], r[i + 1]) for r in rows for i in (1, 3, 5)]  # RAM вільно/мін/блок, PSRAM вільно/мін/блок


def leak(d, times, only):
    """Кожну дію — times разів поспіль (перший — розігрів): середня втрата за раз, Б."""
    def free():
        time.sleep(2)  # таски, що завершились, віддають стек не одразу
        m = re.search(r"free (\d+) (\d+)", d.con.root("lua -e 'local i = sys.info() print(\"free\", i.heap_free, i.psram_free)' | tr '\\t' ' '"))
        return int(m[1]), int(m[2])

    todo = [(n, (lambda n=n: dict(actions(d, 0))[n]())) for n, _ in actions(d, 0) if not n.startswith("app ")]
    todo += [(f"app {a}", (lambda k=k, a=a: dict(actions(d, k))[f"app {a}"]())) for k, a in enumerate(APPS)]
    # Сміття Lua-сервісів (gps — ~100 КБ пилкою) ховає малі втрати; після перезапуску вони стартують знову
    for s in re.findall(r"(?m)^ \[ \+ \] \* (\S+)", d.con.root("service")):
        d.con.root(f"service {s} stop")
    for name, fn in todo:
        if only not in name:
            continue
        seen = []
        for _ in range(times + 1):
            fn()
            d.lua('ui.inject("key", "c") sys.sleep(1500)')
            seen.append(free())
        ram, psram = ((seen[0][k] - seen[-1][k]) / times for k in (0, 1))
        print(f"{name:18} RAM {ram:8.0f}   PSRAM {psram:8.0f}   {[s[1] for s in seen]}")


def main():
    sys.stdout.reconfigure(encoding="utf-8", line_buffering=True)
    ap = argparse.ArgumentParser()
    ap.add_argument("port")
    ap.add_argument("--minutes", type=float, default=60)
    ap.add_argument("--only", default="", help="лише дії, у назві яких є цей текст")
    ap.add_argument("--leak", type=int, default=0, help="повторити кожну дію стільки разів і порахувати втрату")
    args = ap.parse_args()
    device.WORK.mkdir(parents=True, exist_ok=True)
    con = device.Console(args.port)
    ip = re.search(r"connected \S+ (\d+\.\d+\.\d+\.\d+)", con.root("service"))[1]
    before = device.begin(con)
    d = device.Device(con, "soak", ip, device.WORK / "id")
    d.prepare()
    device.clean(con, before)
    con.root(f"mkdir -p /home/{device.USER}/.ssh")
    d.write(f"/home/{device.USER}/.ssh/authorized_keys", (device.WORK / "id.pub").read_text())
    con.root(f"lua -e 'users.set_auto_login(\"{device.USER}\")'")
    d.reboot()
    d.start()
    seen, i, end, last = collections.defaultdict(list), 0, time.time() + args.minutes * 60, d.uptime()
    log = open(device.WORK / "soak.csv", "w", encoding="utf-8")
    problems = []
    try:
        if args.leak:
            leak(d, args.leak, args.only)
            return 0
        while time.time() < end:
            for name, fn in actions(d, i):
                if args.only not in name:
                    continue
                try:
                    fn()
                    d.lua('ui.inject("key", "c") sys.sleep(1500)')
                    m, up = memory(con), d.uptime()
                except (Fail, subprocess.TimeoutExpired) as e:
                    problems.append(f"{time.strftime('%H:%M')} {name}: {str(e)[:500]}")
                    print("!", problems[-1])
                    con.open()
                    m, up = memory(con), d.uptime()
                if up < last:
                    problems.append(f"{time.strftime('%H:%M')} {name}: перезавантаження")
                    print("!", problems[-1], con.root("grep -E '^(====|panic|task|backtrace)' /var/log/crash.log | tail -n 4"))
                last = up
                key = name.split()[0]
                seen[key].append(m)
                log.write(",".join([str(up), name] + [f"{v:.0f}" for v in m]) + "\n")
                log.flush()
            i += 1
            print(f"коло {i}: " + "; ".join(f"{k} {v[-1][0]:.0f}/{v[-1][3]:.0f}" for k, v in seen.items()))
        print("\nвільно, КБ: після першого - другого кола -> наприкінці")
        for k, v in seen.items():
            if len(v) > 3:
                print(f"{k:10} RAM {v[1][0]:6.0f} -> {v[-1][0]:6.0f}   PSRAM {v[1][3]:6.0f} -> {v[-1][3]:6.0f}   блок {v[-1][2]:.0f} / {v[-1][5]:.0f}")
        print("найменше за весь час: RAM %.0f, PSRAM %.0f" % (min(m[1] for v in seen.values() for m in v), min(m[4] for v in seen.values() for m in v)))
        print("проблеми:", *(problems or ["немає"]), sep="\n  ")
        bad = con.root("dmesg | grep -E 'traceback|failed to|out of memory|no mem' | tail -n 10", 30)
        if bad:
            print("журнал:\n" + bad)
    finally:
        device.finish(con, device.Device(con, "finish", ip, None), before)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
