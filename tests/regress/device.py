"""Автотести на самому Knob через USB (root-консоль): ті самі сценарії, що й у симуляторі.

    python tests/regress/run.py --device COM5 [ІМ'Я...]

Сценарії йдуть по одному, від тимчасового користувача regt (у їхньому тексті він замість nilka): домашня, стіл, мова,
дозволи людини — свої, її файлів тести не чіпають. Перед кожним — чиста домашня regt і перезапуск. Наприкінці все
повертається: автовхід, користувачі, пакети, налаштування (prefs), джерела пакетів. Скидання й повне відновлення на
пристрої не ганяємо. Мережеві сценарії ходять на пристрій через WiFi.
"""
import base64
import importlib.util
import io
import json
import pathlib
import re
import shutil
import socket
import subprocess
import time
import traceback

import serial
from PIL import Image

import run as sim_run
from run import CASES, Fail, PROMPT, ROOT, Tester

USER = "regt"
WORK = ROOT / "build/regress-knob"
STATE = WORK / "before.json"  # стан до тестів: якщо прогін обірвався, наступний повертає саме його
ANSI = re.compile(rb"\x1b\[[0-9;?]*[A-Za-z]")
# Що на пристрої не ганяємо: стирає дані людини, потребує пароля root, другого модуля або симулятора
SKIP = {"07_ext": "справжній модуль", "28_low_memory": "вдавана пам'ять", "29_bt_enable": "справжній міст", "08_backup": "повне відновлення", "09_reset": "скидання", "16_servers-web": "пароль root",
        "17_backup_ui": "відновлення й скидання", "23_cron_telnet-telnet": "telnet",
        "31_pc_keyboard": "потрібен комп'ютер; USB забрав би консоль", "33_big_images": "сервер на 127.0.0.1", "35_ir": "вдаване коло TX-RX",
        "39_image_mic_imu": "вдавані мікрофон і датчик", "40_gps": "вдавані піни", "44_ssh_client-keys": "вхід за ключем RSA — лише в симуляторі", "43_pulse_in": "вдавані імпульси"}
# Не для пристрою, де в людини є цей пакет (None — будь-який)
NEEDS_NO_PACKAGE = {"21_repo-screen": None, "30_man-package": "man", "38_asteroids": "asteroids"}
KEEP_PACKAGES = set()


def q(path):
    return "'" + str(path).replace("'", "'\\''") + "'"


class Console:
    """Одна USB-консоль на всіх: команди від root або від іншого користувача (su)."""

    def __init__(self, port):
        self.port, self.s, self.user = port, None, None
        self.open()

    def open(self, timeout=40):
        end = time.time() + timeout
        while True:
            try:
                if self.s:
                    self.s.close()
                self.s = serial.Serial()
                self.s.port, self.s.baudrate, self.s.timeout, self.s.write_timeout = self.port, 115200, 0.02, 3
                self.s.dtr = self.s.rts = False
                self.s.open()
                self.sync(3)
                return
            except (serial.SerialException, OSError, Fail):
                if time.time() > end:
                    raise Fail("USB-консоль не відповідає")
                time.sleep(0.5)

    def sync(self, timeout=8):
        self.s.read(65536)
        end = time.time() + timeout
        while time.time() < end:
            self.s.write(b"\r\n")
            try:
                out = self.until(PROMPT, 1.5)
            except Fail:
                self.s.write(b"\x03")
                continue
            self.user = re.findall(r"(\w+)@[\w-]+:[^\n]*[$#] $", out)[-1]
            return
        raise Fail("немає запрошення консолі")

    def until(self, pattern, timeout):
        raw, end, quiet = b"", time.time() + timeout, 0
        while time.time() < end:
            got = self.s.read(65536)
            raw += got
            quiet = 0 if got else quiet + 1
            if quiet >= 1 and raw:
                text = self.clean(raw)
                if pattern.search(text):
                    return text
        raise Fail(f"немає {pattern.pattern!r} за {timeout} с, прийшло: {self.clean(raw)[-600:]!r}")

    @staticmethod
    def clean(raw):
        return ANSI.sub(b"", raw).decode("utf-8", "replace").replace("\r", "")

    def send(self, line):
        self.s.write(line.encode() + b"\r\n")

    def become(self, user):
        if self.user == user:
            return
        if self.user != "root":
            self.send("exit")
            self.until(PROMPT, 5)
            self.user = "root"
        if user != "root":
            self.send(f"su {user}")
            out = self.until(PROMPT, 5)
            if f"{user}@" not in out:
                raise Fail(f"su {user}: {out}")
            self.user = user
            self.send("cd")
            self.until(PROMPT, 5)

    def run(self, user, cmd, answers=(), timeout=10):
        self.become(user)
        self.send(cmd)
        out = ""
        for question, reply in answers:
            out += self.until(re.compile(question), timeout)
            self.send(reply)
        out += self.until(PROMPT, timeout)
        return "\n".join(out.split("\n")[1:-1]).strip()

    def root(self, cmd, timeout=15):
        return self.run("root", cmd, (), timeout)


class DevSession:
    def __init__(self, con, user):
        self.con, self.user = con, user

    def run(self, cmd, answers=(), timeout=10):
        m = re.match(r"sudo (.*)", cmd)
        if m and self.user == USER:
            return self.con.run("root", m[1], answers, timeout + 10)
        return self.con.run(self.user, cmd, answers, timeout + 10)

    def sudo(self, cmd, timeout=15):
        if self.user != USER:  # сторонній без sudo — відмова без пароля
            return self.con.run(self.user, "sudo " + cmd, (), timeout)
        return self.con.root(cmd, timeout + 20)

    def close(self):
        pass


class DevPath:
    """Файл на пристрої — те, що сценарії роблять із pathlib.Path."""

    def __init__(self, t, path):
        self.t, self.p = t, path.rstrip("/") or "/"

    name = property(lambda s: s.p.rsplit("/", 1)[-1])
    parent = property(lambda s: DevPath(s.t, s.p.rsplit("/", 1)[0]))
    suffix = property(lambda s: pathlib.PurePosixPath(s.p).suffix)

    def __truediv__(self, more):
        return DevPath(self.t, f"{self.p}/{more}")

    def __str__(self):
        return self.p

    def __lt__(self, other):
        return self.p < other.p

    def _test(self, flag):
        return self.t.con.root(f"[ -{flag} {q(self.p)} ] && echo yes") == "yes"

    def exists(self):
        return self._test("e")

    def is_file(self):
        return self._test("f")

    def is_dir(self):
        return self._test("d")

    def _names(self, cmd):
        out = self.t.con.root(cmd, 40)
        return [] if "no such" in out else [s for s in out.split("\n") if s]

    def iterdir(self):
        return [self / n.rstrip("/") for n in self._names(f"ls -A1 {q(self.p)}")]

    def glob(self, pattern):
        rx = re.compile(re.escape(pattern).replace(r"\*", ".*") + "$")
        return [p for p in self.iterdir() if rx.match(p.name)]

    def rglob(self, _):
        return [DevPath(self.t, s) for s in self._names(f"find {q(self.p)}") if s != self.p]

    def relative_to(self, _):
        return self.p

    def stat(self):
        class S:
            st_size = int(self.t.con.root(f"wc -c < {q(self.p)}") or 0)
        return S

    def unlink(self):
        self.t.con.root(f"rm {q(self.p)}")

    def mkdir(self, **_):
        self.t.con.root(f"mkdir -p {q(self.p)}")

    def read_bytes(self):
        out = self.t.con.root(f"base64 {q(self.p)}", 120)
        return base64.b64decode(re.sub(r"\s", "", out))

    def read_text(self, **_):
        return self.read_bytes().decode("utf-8")

    def write_bytes(self, data):
        self.parent.mkdir()
        con = self.t.con
        if len(data) > 12000 and self.t.identity:
            return self._scp(data)
        b = base64.b64encode(data).decode()
        if len(b) < 700:
            con.root(f"echo '{b}' | base64 -d > {q(self.p)}")
            return
        con.root("rm -f /tmp/.b64")
        for i in range(0, len(b), 900):
            con.root(f"echo {b[i:i + 900]} >> /tmp/.b64")
        con.root(f"base64 -d /tmp/.b64 > {q(self.p)}; rm /tmp/.b64")

    def _scp(self, data):
        src = self.t.work / "scp.bin"
        src.write_bytes(data)
        subprocess.run(["scp", "-O", *self.t.ssh_opts, "scp.bin", f"{USER}@{self.t.ip}:/tmp/scp.bin"], cwd=self.t.work, check=True,
                       timeout=60, capture_output=True)
        self.t.con.root(f"mv /tmp/scp.bin {q(self.p)}", 30)

    def write_text(self, text, **_):
        self.write_bytes(text.encode())


PLAIN = "abcdefghijklmnopqrstuvwxyz1234567890\n\x1b\b\t -=[]\\\0;'`,./"
UPPER = "ABCDEFGHIJKLMNOPQRSTUVWXYZ!@#$%^&*()\0\0\0\0\0_+{}|\0:\"~<>?"
KEY_NAMES = ["up", "down", "left", "right", "a", "b", "c", "d", "select", "start"]


class Device(Tester):
    device = True

    def __init__(self, con, name, ip, key):
        super().__init__(name, "knob", 0)
        self.con, self.ip, self.identity = con, ip, key
        self.work = WORK / name
        self.ssh_opts = ["-i", str(key), "-o", "StrictHostKeyChecking=no", "-o", f"UserKnownHostsFile={WORK / 'known'}", "-o", "BatchMode=yes",
                         "-o", "ConnectTimeout=8", "-F", "none"]
        self.cache = (0, None)

    # --- система
    def prepare(self):
        shutil.rmtree(self.work, ignore_errors=True)
        self.work.mkdir(parents=True)

    def start(self, user=USER, password=""):
        self.sessions = {}
        self.login(user, password)
        self.lua("screensaver.wake(600)")

    def stop(self):
        self.sessions = {}

    def restart(self, user=USER, password=""):
        self.reboot()
        self.start(user)

    def reboot(self):
        self.con.root("sync")
        self.con.become("root")
        self.con.send("reboot")
        time.sleep(3)
        self.con.open()
        end, quiet = time.time() + 40, time.time()
        while time.time() - quiet < 3:  # журнал старту йде в консоль — дочекатись тиші
            if self.con.s.read(65536):
                quiet = time.time()
            if time.time() > end:
                raise Fail("журнал старту не вщухає")
        self.con.sync()
        self.cache = (0, None)

    def exited(self, timeout=15):
        raise Fail("на пристрої не підтримано")

    def uptime(self):
        m = re.search(r"(\d+) days?, (\d+):(\d+):(\d+)", self.con.root("uptime"))
        d, h, mi, s = map(int, m.groups())
        return ((d * 24 + h) * 60 + mi) * 60 + s

    def alive(self):
        try:
            return self.uptime() >= 0
        except (Fail, AttributeError):
            return False

    def login(self, user, password):
        self.sessions[user] = DevSession(self.con, user)
        self.con.become(user)
        return self.sessions[user]

    def fresh(self):
        return self.login(USER, "")

    @property
    def sh(self):
        return self.sessions[USER]

    def lua(self, code, timeout=10):
        self.write("/tmp/t.lua", code)
        self.cache = (0, None)
        return self.con.root("lua /tmp/t.lua", timeout + 20)

    def port(self, n):
        return n

    # --- екран
    def sim(self, line, timeout=20):
        code, text = [], False
        for part in line.split(";"):
            w = part.split()
            if not w:
                continue
            a = [int(x) for x in w[1:] if re.fullmatch(r"-?\d+", x)]
            sleep = "sys.sleep(%d)"
            if w[0] == "wait":
                code.append(sleep % a[0])
            elif w[0] == "enc":
                code.append(f'ui.inject("rotate", {a[0]})')
            elif w[0] in ("tap", "press"):
                code.append(f'ui.inject("touch", {a[0]}, {a[1]})')
                if w[0] == "tap":
                    code += [sleep % 80, 'ui.inject("touch")']
            elif w[0] == "release":
                code.append('ui.inject("touch")')
            elif w[0] == "drag":
                code.append('local x, y, u, v = %d, %d, %d, %d ui.inject("touch", x, y) for k = 1, 10 do sys.sleep(20) '
                            'ui.inject("touch", x + (u - x) * k // 10, y + (v - y) * k // 10) end sys.sleep(30) ui.inject("touch")' % tuple(a))
            elif w[0] == "key":
                code.append(f'ui.inject("key", "{KEY_NAMES[a[0]]}")')
            elif w[0] == "kbd":
                code.append(f'ui.inject("kbd", 0x{w[1]}, 0x{w[2] if len(w) > 2 else 0})')
            elif w[0] == "type":
                for ch in part.split("type ", 1)[1]:
                    u = ch in UPPER
                    code.append(f'ui.inject("kbd", {4 + (UPPER if u else PLAIN).index(ch)}, {2 if u else 0}) sys.sleep(20)')
            elif w[0] == "text":
                code.append("io.write(ui.screen_text())")
                text = True
            elif w[0] == "shot":
                self._shot(self.work / w[1])
        if not code:
            return []
        body = " ".join(code)
        one = f"lua -e '{body}'"
        out = self.con.root(one, timeout) if len(one) < 900 and "'" not in body else self.lua(body, timeout)
        if text:
            return ["@text"] + out.split("\n")
        self.cache = (0, None)
        if out:
            raise Fail(f"{line}: {out}")
        return []

    def _labels(self):
        at, was = self.cache
        if was is None or time.time() - at > 0.3:
            was = super()._labels()
            self.cache = (time.time(), was)
        return was

    def _shot(self, path):
        self.con.root("screenshot /tmp/shot.png")
        Image.open(io.BytesIO(DevPath(self, "/tmp/shot.png").read_bytes())).convert("RGB").save(path)

    # --- файли
    def path(self, path):
        return DevPath(self, path)

    def write(self, path, data):
        DevPath(self, path).write_bytes(data.encode() if isinstance(data, str) else data)

    def read(self, path):
        p = DevPath(self, path)
        return p.read_text() if p.exists() else None


def load(path, ip, pc):
    """Сценарій, де людина — regt, а сервери — справжні адреси."""
    text = path.read_text(encoding="utf-8")
    text = re.sub(r"(?<!\.config/)(?<!\^)\bnilka\b(?!\.(?:need|fps|fullscreen|init|update|draw)|-| backup)", USER, text)
    if "ssh_client" not in path.stem:  # той з'єднується сам із собою, а через адресу WiFi lwIP так не вміє
        text = text.replace("127.0.0.1", pc if "repo" in path.stem else ip)
    spec = importlib.util.spec_from_loader(path.stem, loader=None)
    m = importlib.util.module_from_spec(spec)
    m.__file__ = str(path)
    exec(compile(text, str(path), "exec"), m.__dict__)
    return m


def prefs(con):
    out = {}
    for line in con.root("prefs", 30).split("\n"):
        m = re.match(r"(\S+) (\S+) = (.*)$", line)
        if m and m[3] not in ("<binary>", "******") and not m[1].startswith(("nvs.", "phy", "nimble")):
            out[m[1] + " " + m[2]] = m[3]
    return out


def packages(con):
    return set(re.findall(r"(?m)^([\w-]+)\s+\d[\w.]*", con.root("pkg list", 20)))


def users_now(con):
    return set(re.findall(r"(?m)^U (\S+)", con.root("lua -e 'for _, u in ipairs(users.list()) do print(\"U \" .. u.name) end'")))


TEMP = "/sd/*.zip /flash/lua/u.lua /tmp/*.txt /tmp/*.png /tmp/*.lua /tmp/tab /tmp/*.zip /etc/crontab /tmp/a /tmp/a.tgz /tmp/w /sd/usr/apps/asteroids /home/bob"


def leftovers(con):
    """Файли, які лишають сценарії (у спільних місцях — тут можуть лежати й файли людини)."""
    return [s for s in con.root(f"for f in {TEMP}; do [ -e \"$f\" ] && echo \"$f\"; done").split("\n") if s.startswith("/")]


def snapshot(con):
    files = [s for s in con.root("find /home /etc /usr /sd/backup", 60).split("\n") if "/var/" not in s]
    return dict(auto=con.root("lua -e 'print(users.auto_login())'"), prefs=prefs(con), packages=sorted(packages(con)),
                users=sorted(users_now(con)), temp=leftovers(con), sources=con.root("cat /etc/pkg/sources.list"), files=files)


def clean(con, before):
    """Прибрати сліди сценарію: пакети, чужі користувачі, файли regt, змінені налаштування."""
    for p in packages(con) - set(before["packages"]):
        con.root(f"pkg purge -f {p}", 40)
    for u in users_now(con) - set(before["users"]) - {USER}:
        con.root(f"userdel {u}")
        con.root(f"rm -rf /home/{u} /etc/permissions/{u}.conf")
    con.root(f"rm -rf /home/{USER} /etc/permissions/{USER}.conf; mkdir /home/{USER}")
    for f in leftovers(con):  # лише те, чого до тестів не було
        if f not in before["temp"]:
            con.root(f"rm -rf {q(f)}")
    now = prefs(con)
    for k in sorted(set(now) | set(before["prefs"])):
        if now.get(k) != before["prefs"].get(k):
            ns, key = k.split(" ")
            if k in before["prefs"]:
                con.root(f"prefs set {ns} {key} {q(before['prefs'][k])}")
            else:
                con.root(f"prefs rm {ns} {key}")


def begin(con):
    if STATE.exists():
        before = json.loads(STATE.read_text(encoding="utf-8"))
        print("попередній прогін обірвався — беру його початковий стан")
    else:
        before = snapshot(con)
        STATE.write_text(json.dumps(before, ensure_ascii=False, indent=1), encoding="utf-8")
    con.root(f"lua -e 'users.add(\"{USER}\") users.set_password(\"{USER}\", \"{USER}\")'")
    con.root(f"usermod -aG sudo {USER}")
    return before


def finish(con, d, before):
    con.root(f"lua -e 'users.set_auto_login(\"{before['auto']}\")'")
    clean(con, before)
    d.write("/etc/pkg/sources.list", before["sources"] + "\n" if before["sources"] else "")
    d.reboot()
    con.root(f"userdel {USER}")
    con.root(f"rm -rf /home/{USER} /etc/permissions/{USER}.conf")
    after = snapshot(con)
    diff = {k: [sorted(set(before[k]) - set(after[k])), sorted(set(after[k]) - set(before[k]))] if isinstance(before[k], list) else
            [before[k], after[k]] for k in before if before[k] != after[k]}
    diff = {k: v for k, v in diff.items() if v != [[], []]}
    print("стан пристрою повернуто" if not diff else "різниця з початковим станом: " + json.dumps(diff, ensure_ascii=False, indent=1))
    STATE.unlink()


def main(port, names, keep=False):
    WORK.mkdir(parents=True, exist_ok=True)
    con = Console(port)
    ip = re.search(r"\d+\.\d+\.\d+\.\d+", con.root("ip")or "")
    ip = re.search(r"connected \S+ (\d+\.\d+\.\d+\.\d+)", con.root("service"))
    ip = ip[1] if ip else "0.0.0.0"
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.connect((ip, 9))
    pc = s.getsockname()[0]
    s.close()
    key = WORK / "id"
    if not key.exists():
        subprocess.run(["ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-f", str(key)], check=True)
    before = begin(con)
    failed, count, began = [], 0, time.time()
    d = None
    try:
        for p in sorted(CASES.glob("*.py")):
            m = load(p, ip, pc)
            for v in getattr(m, "VARIANTS", (None,)):
                name = p.stem if v is None else f"{p.stem}-{v.replace('/', '-')}"
                if names and not any(n in name for n in names):
                    continue
                why = SKIP.get(p.stem) or SKIP.get(name)
                if p.stem.startswith("19") and v in before["packages"]:
                    why = "пакет людини"
                if name in NEEDS_NO_PACKAGE and (NEEDS_NO_PACKAGE[name] or next(iter(before["packages"]), None)) in before["packages"]:
                    why = "пакети людини"
                if "knob" not in getattr(m, "BOARDS", ("knob",)):
                    why = "не для Knob"
                if why:
                    print(f"skip  {name:28} {why}")
                    continue
                count += 1
                d = Device(con, name, ip, key)
                at, error, mem = time.time(), None, ""
                try:
                    d.prepare()
                    clean(con, before)
                    con.root(f"mkdir -p /home/{USER}/.ssh")
                    d.write(f"/home/{USER}/.ssh/authorized_keys", (WORK / "id.pub").read_text())
                    con.root(f"lua -e 'users.set_auto_login(\"{USER}\")'")
                    d.reboot()
                    d.start()
                    up, t0 = d.uptime(), time.time()
                    d.booted = lambda: None
                    reboots = []
                    d.reboot = lambda f=d.reboot: (reboots.append(1), f())
                    m.run(d, v) if v else m.run(d)
                    if not reboots and d.uptime() < up + (time.time() - t0) * 0.5:
                        raise Fail("пристрій перезавантажився сам")
                except Exception as e:
                    line = next((f.lineno for f in reversed(traceback.extract_tb(e.__traceback__)) if "cases" in f.filename), 0)
                    error = f"рядок {line}: " + (str(e) if isinstance(e, Fail) else traceback.format_exc())
                    try:
                        con.open()
                        d._shot(d.work / "fail.png")
                    except Exception:
                        pass
                try:
                    con.sync()
                    log = con.root("dmesg", 30)
                    (d.work / "dmesg.log").write_text(log, encoding="utf-8")
                    if "previous run crashed" in log:
                        error = (error or "") + "\nпадіння:\n" + con.root("head -n 40 /var/log/crash.log")
                    if not error and not getattr(m, "ERRORS_EXPECTED", False):
                        lines = [s for s in log.split("\n") if re.search(r"stack traceback|\.lua:\d+: |heap corruption", s)]
                        if lines:
                            error = "помилка в журналі:\n" + "\n".join(lines[:10])
                    rows = re.findall(r"(?m)^(RAM|PSRAM)\s+\S+ \S+\s+(\S+ \S+)\s+(\S+ \S+)", con.root("free"))
                    mem = "; ".join(f"{a} {b}, мін {c}" for a, b, c in rows)
                except Exception as e:
                    error = (error or "") + f"\nпісля сценарію: {e}"
                print(f"{'FAIL' if error else 'ok':5} {name:28} {d.checks:3} перевірок, {time.time() - at:.0f} с; {mem}" + (f"\n      {error}" if error else ""), flush=True)
                if error:
                    failed.append(name)
    finally:
        con.open()
        if d and not keep:
            finish(con, Device(con, "finish", ip, None), before)
    print(f"\n{count - len(failed)} з {count}, {time.time() - began:.0f} с" + (f"; не пройшли: {', '.join(failed)}" if failed else ""))
    return 1 if failed else 0
