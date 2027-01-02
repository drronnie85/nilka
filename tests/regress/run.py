#!/usr/bin/env python3
"""Автотести nilka в ПК-симуляторі.

    python tests/regress/run.py              # усі сценарії
    python tests/regress/run.py perm files   # лише названі (частина імені)
    python tests/regress/run.py --list

Сценарій — tests/regress/cases/NN_name.py з функцією run(t); опис — docstring. Кожен має свій симулятор: чиста тека
build/regress/ІМ'Я (свої /sd, /flash, налаштування) і свої порти, тож сценарії йдуть паралельно й не заважають один
одному. Команди — через telnet, екран — через --stdin симулятора. Спершу зібрати: sim/run.ps1 both -NoRun.
"""
import argparse
import concurrent.futures
import importlib.util
import io
import os
import pathlib
import queue
import re
import shutil
import socket
import subprocess
import sys
import threading
import time
import traceback
import zipfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
SIM = ROOT / "build/sim/Release"
WORK = ROOT / "build/regress"
CASES = pathlib.Path(__file__).resolve().parent / "cases"
KEYS = {"up": 0, "down": 1, "left": 2, "right": 3, "a": 4, "b": 5, "c": 6, "d": 7, "select": 8, "start": 9}
KBD = {"up": 52, "down": 51, "left": 50, "right": "4f", "a": 28, "b": 29, "start": 65}  # USB HID
PROMPT = re.compile(r"\w+@[\w-]+:[^\n]*[$#] $")


class Fail(Exception):
    pass


class Session:
    """Сеанс telnet: run(команда) -> її вивід."""

    def __init__(self, port, user, password):
        self.user, self.password = user, password
        self.sock = socket.create_connection(("127.0.0.1", port), 3)
        self.sock.settimeout(0.05)
        self._until(re.compile(r"login: $"), 5)
        self._send(user)
        self._until(re.compile(r"[Pp]assword: ?$"), 5)
        self._send(password)
        self._until(PROMPT, 5)

    def _send(self, line):
        self.sock.sendall(line.encode() + b"\r\n")

    def _until(self, pattern, timeout):
        raw, end = b"", time.time() + timeout
        while time.time() < end:
            try:
                got = self.sock.recv(65536)
                if not got:
                    raise Fail("з'єднання закрито: " + self._clean(raw))
                raw += got
            except TimeoutError:
                if pattern.search(self._clean(raw)):
                    return self._clean(raw)
        raise Fail(f"немає {pattern.pattern!r} за {timeout} с, прийшло: {self._clean(raw)!r}")

    @staticmethod
    def _clean(raw):
        text = re.sub(rb"\xff[\xfb-\xfe].", b"", raw).decode("utf-8", "replace")
        return re.sub(r"\x1b\[[0-9;?]*[A-Za-z]", "", text).replace("\r", "")

    def run(self, cmd, answers=(), timeout=10):
        """answers — [(шаблон питання, відповідь), ...] по черзі; питання не з'явилось — помилка."""
        self._send(cmd)
        out = ""
        for question, reply in answers:
            out += self._until(re.compile(question), timeout)
            self._send(reply)
        out += self._until(PROMPT, timeout)
        lines = out.split("\n")
        return "\n".join(lines[1:-1]).strip()  # без луни команди й запрошення

    def sudo(self, cmd, timeout=15):
        self._send("sudo " + cmd)
        out = self._until(re.compile(r"[Pp]assword[^\n]*: ?$|" + PROMPT.pattern), timeout)
        if not PROMPT.search(out):
            self._send(self.password)
            out = "\n" + self._until(PROMPT, timeout).lstrip("\n")
        return "\n".join(out.split("\n")[1:-1]).strip()

    def close(self):
        self.sock.close()


class Tester:
    """Те, що отримує сценарій."""

    def __init__(self, name, board, offset):
        self.name, self.board, self.offset = name, board, offset
        self.work = WORK / name
        self.proc = None
        self.sessions = {}
        self.checks = 0
        self.lines = queue.Queue()

    def port(self, n):
        """Порт сервера пристрою n (23, 21, 80...) на ПК."""
        return n + self.offset

    # --- симулятор
    def prepare(self):
        self.work.mkdir(parents=True)
        shutil.copytree(ROOT / "rom", self.work / "rom")
        (self.work / "nilka_fs/sd").mkdir(parents=True)
        shutil.copytree(ROOT / "data", self.work / "nilka_fs/flash")
        (self.work / "nilka_prefs.txt").write_text("telnet\tenabled\t1\n", encoding="utf-8")

    def _reader(self, proc):
        with open(self.work / "sim.log", "ab") as log:
            for raw in proc.stdout:
                log.write(raw)
                log.flush()
                self.lines.put(raw.decode("utf-8", "replace").rstrip("\r\n"))
        self.lines.put(None)

    def start(self, user="nilka", password="nilka"):
        env = dict(os.environ, NILKA_SIM_PORTS=str(self.offset))
        self.lines = queue.Queue()
        self.proc = subprocess.Popen([str(SIM / f"nilka_sim_{self.board}.exe"), "--zoom", "1", "--stdin"], cwd=self.work,
                                     env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                     creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        threading.Thread(target=self._reader, args=(self.proc,), daemon=True).start()
        end = time.time() + 20
        while time.time() < end:
            if self.proc.poll() is not None:
                raise Fail(f"симулятор завершився: код {self.proc.returncode}")
            try:
                self.login(user, password)
                return
            except (OSError, Fail):
                time.sleep(0.3)
        raise Fail("telnet не відповів за 20 с")

    def stop(self):
        for s in self.sessions.values():
            s.close()
        self.sessions = {}
        if self.proc and self.proc.poll() is None:  # лише свій процес
            self.proc.kill()
            self.proc.wait()

    def restart(self, user="nilka", password="nilka"):
        self.stop()
        self.start(user, password)

    def exited(self, timeout=15):
        """Дочекатись, поки система сама перезапуститься (у симуляторі — процес завершується)."""
        try:
            self.proc.wait(timeout)
        except subprocess.TimeoutExpired:
            raise Fail("система не перезапустилась")
        self.stop()

    # --- екран
    def sim(self, line, timeout=20):
        """Команда сценарію симулятора (tap, drag, key, enc, type, shot...) -> рядки її відповіді."""
        while not self.lines.empty():
            self.lines.get()
        try:
            self.proc.stdin.write(line.encode() + b"\n")
            self.proc.stdin.flush()
        except OSError:
            raise Fail(f"симулятор завершився до {line!r}")
        out, end = [], time.time() + timeout
        while True:
            try:
                got = self.lines.get(timeout=max(0.01, end - time.time()))
            except queue.Empty:
                raise Fail(f"симулятор не відповів на {line!r}")
            if got is None:
                raise Fail(f"симулятор завершився на {line!r}: код {self.proc.wait(5) & 0xffffffff:#x}")
            if got == "@ok":
                return out
            out.append(got)

    def labels(self):
        """Видимі написи: [(x, y, w, h, текст)]."""
        return [a[:5] for a in self._labels()]

    def _labels(self):
        out = self.sim("text")
        out = out[out.index("@text") + 1:] if "@text" in out else []
        found = [re.match(r"(-?\d+) (-?\d+) (\d+) (\d+) ([01]) (.*)", s) for s in out]
        return [(int(m[1]), int(m[2]), int(m[3]), int(m[4]), m[6], m[5] == "1") for m in found if m]

    def title(self):
        """Заголовок екрана: найбільший напис (дуга на Knob) чи верхній (Лілка)."""
        all_ = self.labels()
        if not all_:
            return ""
        return max(all_, key=lambda a: a[2] * a[3])[4] if self.board == "knob" else min(all_, key=lambda a: a[1])[4]

    def items(self):
        """Усі пункти відкритого меню, згори вниз."""
        time.sleep(0.6)
        for _ in self._scan((-1,)):  # на початок
            pass
        seen = []
        for _ in self._scan((1,)):
            for line in [" ".join(re.sub(r"[\ue000-\uf8ff]", "", s).split()) for s in self.selected().split("\n")]:
                if line and line not in seen:
                    seen.append(line)
                if line:
                    break
        return seen

    def screen(self):
        return "\n".join(s[4] for s in self.labels())

    def see(self, pattern, timeout=8):
        """Дочекатись напису на екрані -> (x, y) його середини."""
        end = time.time() + timeout
        while True:
            all_ = self.labels()
            for x, y, w, h, text in sorted(all_, key=lambda a: a[2] * a[3]):  # заголовок дугою — на весь екран, останнім
                if re.search(pattern, text):
                    self.checks += 1
                    return x + w // 2, y + h // 2
            if time.time() > end:
                raise Fail(f"на екрані немає {pattern!r}:\n" + "\n".join(a[4] for a in all_))
            time.sleep(0.2)

    def gone(self, pattern, timeout=8):
        self.wait(lambda: not re.search(pattern, self.screen()), f"зникне {pattern!r} з екрана", timeout)

    def tap(self, pattern, timeout=8):
        self.see(pattern, timeout)
        time.sleep(0.5)  # анімація переходу; діалоги перші 500 мс не приймають відповіді
        x, y = self.see(pattern, timeout)
        self.sim(f"tap {x} {y}")
        time.sleep(0.3)

    def open(self, pattern):
        """Знайти пункт меню, прокручуючи вниз, і відкрити його: Knob — дотиком, Лілка — кнопкою A."""
        time.sleep(0.6)
        for step in self._scan():
            hits = [a for a in self.labels() if re.search(pattern, a[4]) and a[2] * a[3] < 20000]
            if hits and self.board == "knob":
                x, y = hits[0][0] + hits[0][2] // 2, hits[0][1] + hits[0][3] // 2
                self.sim(f"tap {x} {y}")
                time.sleep(0.35)
                if abs(y - 180) > 12:  # сусід каруселі: перший тап лише вибирає
                    self.sim("tap 180 180")
                    time.sleep(0.35)
                self.checks += 1
                return
            if self.board != "knob" and re.search(pattern, self.selected(), re.M):
                self.key("a")
                self.checks += 1
                return
        raise Fail(f"у меню немає {pattern!r}:\n{self.screen()}")

    def _scan(self, ways=(1, -1)):
        """Іти меню вниз до кінця, потім угору до початку; кожен крок — новий вибраний пункт."""
        yield
        for step in ways:
            same = 0
            while same < 2:
                was = self.screen(), self.selected()
                if self.board == "knob":
                    self.sim(f"enc {step}")
                else:
                    self.key("down" if step > 0 else "up")
                time.sleep(0.35)
                same = same + 1 if (self.screen(), self.selected()) == was else 0
                yield

    def selected(self):
        """Вибраний пункт меню."""
        return "\n".join(a[4] for a in self._labels() if a[5])

    def find(self, pattern):
        """Зробити пункт меню вибраним, нічого не відкриваючи."""
        time.sleep(0.6)
        for step in self._scan():
            if re.search(pattern, self.selected(), re.M):
                return
        raise Fail(f"у меню немає {pattern!r}:\n{self.screen()}")

    def menu(self, pattern):
        """Меню пункту: Knob — довгий дотик, Лілка — кнопка Start (Меню)."""
        self.find(pattern)
        if self.board == "knob":
            time.sleep(0.4)  # прокрутка
            self.sim("press 180 180; wait 900; release")
        else:
            self.key("start")
        time.sleep(0.6)

    def answer(self, yes=True):
        """Відповісти на питання Так / Ні."""
        self.see("^(Yes|Так)$")
        time.sleep(0.7)
        if self.board == "knob":
            self.tap("^(Yes|Так)$" if yes else "^(No|Ні)$")
        else:
            for _ in range(3):
                if re.search("^(Yes|Так)$" if yes else "^(No|Ні)$", self.selected(), re.M):
                    break
                self.key("left" if yes else "right")
            self.key("a")

    def enter(self, text):
        """Набрати текст фізичною клавіатурою в полі вводу і підтвердити."""
        time.sleep(0.7)
        self.sim("type " + text)
        self.sim("kbd 28")  # Enter
        time.sleep(0.5)

    def back(self, n=1):
        for _ in range(n):
            if self.board == "knob":
                self.sim("drag 180 4 180 356")  # повний свайп згори вниз
            else:
                self.key("b")
            time.sleep(0.7)

    def key(self, *names):
        for n in names:
            self.sim(f"kbd {KBD[n]}" if self.board in ("cardputer", "tdeck") else f"key {KEYS[n]}")  # там клавіатура, а не кнопки
            time.sleep(0.25)

    def shot(self, name):
        """Кадр у build/regress/СЦЕНАРІЙ/NAME.bmp."""
        self.sim(f"shot {name}.bmp")

    def alive(self):
        return self.proc.poll() is None

    # --- команди
    def login(self, user, password):
        if user in self.sessions:
            self.sessions.pop(user).close()
        self.sessions[user] = Session(self.port(23), user, password)
        return self.sessions[user]

    def fresh(self):
        """Закрити всі сеанси (їх у пристрою лише кілька) і ввійти наново."""
        for s in self.sessions.values():
            s.close()
        self.sessions = {}
        for _ in range(20):  # закриття пристрій помічає не миттю
            try:
                return self.login("nilka", "nilka")
            except Fail:
                time.sleep(0.2)
        raise Fail("не вдалося ввійти")

    @property
    def sh(self):
        return self.sessions["nilka"]

    def lua(self, code, timeout=10):
        """Lua від root (без дозволів) — для перевірки стану."""
        self.write("/tmp/t.lua", code)
        return self.sh.sudo("lua /tmp/t.lua", timeout)

    # --- файли пристрою (тека на ПК)
    def path(self, path):
        if path.startswith("/home/"):
            path = "/sd" + path
        if path.startswith("/tmp/"):
            path = "/sd" + path
        return self.work / "nilka_fs" / path.lstrip("/")

    def write(self, path, data):
        p = self.path(path)
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(data.encode() if isinstance(data, str) else data)

    def read(self, path):
        p = self.path(path)
        return p.read_text(encoding="utf-8") if p.exists() else None

    def package(self, name, install, files):
        """Зібрати пакет /sd/NAME.zip: install — текст install.lua, files — {ім'я в теці застосунку: текст}; з "/" — від кореня архіву."""
        buf = io.BytesIO()
        with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as z:
            z.writestr("install.lua", install)
            for f, text in files.items():
                z.writestr(f[1:] if f[0] == "/" else "app/" + f, text)
        self.write(f"/sd/{name}.zip", buf.getvalue())
        return f"/sd/{name}.zip"

    # --- перевірки
    def check(self, ok, what):
        self.checks += 1
        if not ok:
            raise Fail(what)

    def has(self, text, part, what=""):
        self.check(re.search(part, text or ""), f"{what or 'вивід'}: немає {part!r} у:\n{text}")

    def hasnt(self, text, part, what=""):
        self.check(not re.search(part, text or ""), f"{what or 'вивід'}: зайве {part!r} у:\n{text}")

    def equal(self, got, want, what=""):
        self.check(got == want, f"{what or 'значення'}: {got!r}, а треба {want!r}")

    def wait(self, fn, what, timeout=8):
        end = time.time() + timeout
        while time.time() < end:
            if fn():
                self.checks += 1
                return
            time.sleep(0.2)
        raise Fail(f"не дочекались ({timeout} с): {what}")


def load(path):
    spec = importlib.util.spec_from_file_location(path.stem, path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


# Зсуви портів: до 48500 — далі порти, які Windows роздає сама або тримає зайнятими. Звільнений іде в кінець черги
OFFSETS = queue.Queue()
for _i in range(78):
    OFFSETS.put(10000 + _i * 500)


def execute(name, board, module, variant):
    """Один сценарій у своєму симуляторі -> (ім'я, помилка | None, рядок звіту)."""
    offset = OFFSETS.get()
    try:
        return attempt(Tester(name, board, offset), name, module, variant)
    finally:
        OFFSETS.put(offset)


def attempt(t, name, module, variant):
    at, error = time.time(), None
    try:
        t.prepare()
        t.start()
        module.run(t, variant) if variant else module.run(t)
        if not t.alive():
            raise Fail("симулятор упав")
    except Exception as e:  # сценарій не має зупиняти решту
        error = str(e) if isinstance(e, Fail) else traceback.format_exc()
        if t.proc and t.alive():
            try:
                t.shot("fail")
            except Fail:
                pass
        line = next((f.lineno for f in reversed(traceback.extract_tb(e.__traceback__)) if "cases" in f.filename), 0)
        error = f"рядок {line}: {error}"
    finally:
        t.stop()
    log = (t.work / "sim.log").read_text(encoding="utf-8", errors="replace") if (t.work / "sim.log").exists() else ""
    if not error and not getattr(module, "ERRORS_EXPECTED", False):
        bad = [s for s in log.split("\n") if re.search(r"stack traceback|\.lua:\d+: |heap corruption", s)]
        if bad:
            error = "помилка в журналі:\n" + "\n".join(bad[:10])
    if "*** crash" in log:
        error = (error or "") + "\n" + log[log.index("*** crash"):][:3000]
    return name, error, f"{t.checks:3} перевірок, {time.time() - at:.1f} с"


def main():
    sys.stdout.reconfigure(encoding="utf-8", line_buffering=True)
    ap = argparse.ArgumentParser(description="nilka regression tests")
    ap.add_argument("names", nargs="*", help="частини імен сценаріїв; без них — усі")
    ap.add_argument("--list", action="store_true")
    ap.add_argument("-j", type=int, default=16, help="скільки сценаріїв водночас")
    ap.add_argument("--device", metavar="PORT", help="на справжньому Knob через USB (device.py), а не в симуляторі")
    ap.add_argument("--keep", action="store_true", help="з --device: не повертати стан наприкінці (далі буде ще прогін)")
    args = ap.parse_args()
    if args.device:
        sys.modules["run"] = sys.modules["__main__"]
        import device
        return device.main(args.device, args.names, args.keep)
    cases = []
    for p in sorted(CASES.glob("*.py")):
        m = load(p)
        for board in getattr(m, "BOARDS", ("knob",)):
            name = p.stem + ("" if board == "knob" else "@" + board)
            for v in getattr(m, "VARIANTS", (None,)):  # той самий сценарій частинами: run(t, частина)
                full = name if v is None else f"{p.stem}-{v.replace('/', '-')}" + ("" if board == "knob" else "@" + board)
                if not args.names or any(n in full for n in args.names):
                    cases.append((full, board, m, v))
    if args.list or not cases:
        for name, _, m, _ in cases:
            print(f"{name:24} {(m.__doc__ or '').strip().splitlines()[0]}")
        return 0 if cases else 1
    for board in {c[1] for c in cases}:
        if not (SIM / f"nilka_sim_{board}.exe").exists():
            sys.exit(f"немає симулятора {board}\nзберіть: powershell -File sim/run.ps1 {board} -NoRun")

    if WORK.exists():
        shutil.rmtree(WORK)
    failed, began = [], time.time()
    with concurrent.futures.ThreadPoolExecutor(args.j) as pool:
        jobs = [pool.submit(execute, *c) for c in cases]
        for job in concurrent.futures.as_completed(jobs):
            name, error, report = job.result()
            print(f"{'FAIL' if error else 'ok':5} {name:24} {report}" + (f"\n      {error}" if error else ""))
            if error:
                failed.append(name)
    print(f"\n{len(cases) - len(failed)} з {len(cases)}, {time.time() - began:.0f} с" + (f"; не пройшли: {', '.join(sorted(failed))}" if failed else ""))
    if failed:
        print(f"журнали: {WORK}/СЦЕНАРІЙ/sim.log, екран — fail.bmp")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
