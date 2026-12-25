#!/usr/bin/env python3
"""Автотести nilka в ПК-симуляторі.

    python tests/regress/run.py              # усі сценарії
    python tests/regress/run.py perm files   # лише названі (частина імені)
    python tests/regress/run.py --list

Сценарій — tests/regress/cases/NN_name.py з функцією run(t); опис — docstring. Симулятор стартує один раз у чистій теці
build/regress (свої /sd, /flash, налаштування), команди йдуть через telnet. Спершу зібрати: sim/run.ps1 knob -NoRun.
"""
import argparse
import importlib.util
import io
import pathlib
import re
import shutil
import socket
import subprocess
import sys
import time
import traceback
import zipfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
EXE = ROOT / "build/sim/Release/nilka_sim_knob.exe"
WORK = ROOT / "build/regress"
CASES = pathlib.Path(__file__).resolve().parent / "cases"
PORT = 23
PROMPT = re.compile(r"\w+@[\w-]+:[^\n]*[$#] $")


class Fail(Exception):
    pass


class Session:
    """Сеанс telnet: run(команда) -> її вивід."""

    def __init__(self, user, password):
        self.user, self.password = user, password
        self.sock = socket.create_connection(("127.0.0.1", PORT), 3)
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
            out += self._until(PROMPT, timeout)
        return "\n".join(out.split("\n")[1:-1]).strip()

    def close(self):
        self.sock.close()


class Tester:
    """Те, що отримує сценарій."""

    def __init__(self):
        self.proc = None
        self.sessions = {}
        self.checks = 0

    # --- симулятор
    def start(self):
        self.log = open(WORK / "sim.log", "ab")
        self.proc = subprocess.Popen([str(EXE), "--zoom", "1"], cwd=WORK, stdout=self.log, stderr=self.log)
        end = time.time() + 20
        while time.time() < end:
            if self.proc.poll() is not None:
                raise Fail(f"симулятор завершився: код {self.proc.returncode}")
            try:
                self.login("nilka", "nilka")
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
        self.log.close()

    def restart(self):
        self.stop()
        self.start()

    def alive(self):
        return self.proc.poll() is None

    # --- команди
    def login(self, user, password):
        if user in self.sessions:
            self.sessions.pop(user).close()
        self.sessions[user] = Session(user, password)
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
        return WORK / "nilka_fs" / path.lstrip("/")

    def write(self, path, data):
        p = self.path(path)
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(data.encode() if isinstance(data, str) else data)

    def read(self, path):
        p = self.path(path)
        return p.read_text(encoding="utf-8") if p.exists() else None

    def package(self, name, install, files):
        """Зібрати пакет /sd/NAME.zip: install — текст install.lua, files — {ім'я в теці застосунку: текст}."""
        buf = io.BytesIO()
        with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as z:
            z.writestr("install.lua", install)
            for f, text in files.items():
                z.writestr("app/" + f, text)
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


def prepare():
    if not EXE.exists():
        sys.exit(f"немає {EXE}\nзберіть: powershell -File sim/run.ps1 knob -NoRun")
    running = subprocess.run(["tasklist", "/FI", "IMAGENAME eq nilka_sim_knob.exe"], capture_output=True, text=True,
                             errors="replace").stdout
    if "nilka_sim_knob" in running:
        sys.exit("симулятор уже запущено — закрийте його: порт 23 один на всіх")
    if WORK.exists():
        shutil.rmtree(WORK)
    WORK.mkdir(parents=True)
    shutil.copytree(ROOT / "rom", WORK / "rom")
    (WORK / "nilka_fs/sd").mkdir(parents=True)
    shutil.copytree(ROOT / "data", WORK / "nilka_fs/flash")
    (WORK / "nilka_prefs.txt").write_text("telnet\tenabled\t1\n", encoding="utf-8")


def load(path):
    spec = importlib.util.spec_from_file_location(path.stem, path)
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def main():
    sys.stdout.reconfigure(encoding="utf-8")
    ap = argparse.ArgumentParser(description="nilka regression tests")
    ap.add_argument("names", nargs="*", help="частини імен сценаріїв; без них — усі")
    ap.add_argument("--list", action="store_true")
    args = ap.parse_args()
    paths = [p for p in sorted(CASES.glob("*.py")) if not args.names or any(n in p.stem for n in args.names)]
    cases = [(p.stem, load(p)) for p in paths]
    if args.list or not cases:
        for name, m in cases:
            print(f"{name:20} {(m.__doc__ or '').strip().splitlines()[0]}")
        return 0 if cases else 1

    prepare()
    t = Tester()
    failed = []
    began = time.time()
    try:
        t.start()
        for name, m in cases:
            at, t.checks = time.time(), 0
            try:
                if not t.alive():
                    t.restart()
                t.fresh()
                m.run(t)
                if not t.alive():
                    raise Fail("симулятор упав")
                print(f"ok    {name:20} {t.checks:3} перевірок, {time.time() - at:.1f} с")
            except Exception as e:  # сценарій не має зупиняти решту
                failed.append(name)
                print(f"FAIL  {name:20} {e}")
                if not isinstance(e, Fail):
                    traceback.print_exc()
    finally:
        t.stop()
    print(f"\n{len(cases) - len(failed)} з {len(cases)}, {time.time() - began:.0f} с" + (f"; не пройшли: {', '.join(failed)}" if failed else ""))
    if failed:
        print(f"журнал симулятора: {WORK / 'sim.log'}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
