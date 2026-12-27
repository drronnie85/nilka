"""Репозиторій пакетів: update, встановлення із залежностями, upgrade, підробки, дозволи понад індекс, згода на root."""
import hashlib
import http.server
import threading

BOARDS = ("knob", "cardputer")  # cardputer — без PSRAM: екран закривається на час команди (ui.run_alone)
VARIANTS = ("install", "bad", "consent", "screen")


class Repo:
    """Репозиторій на ПК: files — шлях -> байти, індекс збирається з packages."""

    def __init__(self, t):
        self.t, self.packages, self.files, self.hits = t, {}, {}, []
        repo = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                path = self.path.lstrip("/")
                repo.hits.append(path)
                data = repo.index() if path == "index.lua" else repo.files.get(path)
                self.send_response(200 if data is not None else 404)
                self.send_header("Content-Length", str(len(data or b"")))
                self.end_headers()
                self.wfile.write(data or b"")

            def log_message(self, *a):
                pass

        self.srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.url = f"http://127.0.0.1:{self.srv.server_port}"
        threading.Thread(target=self.srv.serve_forever, daemon=True).start()

    def add(self, name, version="1.0", spec="", files=None, **index):
        t = self.t
        path = t.package(name, f'return {{ name="{name}", version="{version}", main="{name}.lua"{spec} }}',
                         files or {name + ".lua": f'print("{name} {version}")'})
        data = t.path(path).read_bytes()
        t.path(path).unlink()
        file = f"pkgs/{name}-{version}.zip"
        self.files[file] = data
        entry = dict(name=name, version=version, file=file, size=len(data), sha256=hashlib.sha256(data).hexdigest(),
                     permissions="{}")
        entry.update(index)
        self.packages[name] = {k: v for k, v in entry.items() if v is not None}

    def index(self):
        def value(v):
            return str(v) if isinstance(v, int) or str(v).startswith("{") else '"' + v + '"'

        rows = ["{" + ", ".join(f"{k} = {value(v)}" for k, v in p.items()) + "}" for p in self.packages.values()]
        return ("return {packages = {" + ",\n".join(rows) + "}}").encode()


def run(t, part):
    repo = Repo(t)
    try:
        t.write("/sd/etc/pkg/sources.list", "")
        t.has(t.sh.sudo(f"pkg source add {repo.url}/"), "added")
        t.has(t.sh.sudo(f"pkg source add {repo.url}"), "already")
        t.has(t.sh.run("pkg sources"), "^" + repo.url.replace(".", r"\.") + "$")
        {"install": install, "bad": bad, "consent": consent, "screen": screen}[part](t, repo)
    finally:
        repo.srv.shutdown()


def quiet(t, cmd):
    """Команда root без термінала (як із розкладу): питати нема в кого."""
    t.lua(f'os.execute("{cmd} </dev/null >/tmp/out.txt 2>&1")', 20)
    return t.read("/tmp/out.txt")


def install(t, repo):
    sh = t.sh
    repo.add("base", "1.0")
    repo.add("mid", "1.0", ', depends={"base>=1.0"}', depends='{"base>=1.0"}')
    repo.add("top", "1.0", ', depends={"mid"}', depends='{"mid"}', title="Верх")
    repo.add("hw", "1.0", ', requires={"warp"}', requires='{"warp"}')
    t.has(sh.sudo("pkg update"), "4 packages")
    t.has(sh.run("pkg search верх"), "nothing|Верх")
    t.has(sh.run("pkg search top"), r"top\s+1\.0\s+Верх")
    t.has(sh.run("pkg info top"), r"(?s)not installed.*Depends: mid")
    out = sh.sudo("pkg install top", 30)
    t.has(out, r"(?s)Installing mid \(needed by top\).*Installing base \(needed by mid\)")
    t.has(sh.run("pkg list"), r"(?s)base.*mid.*top")
    t.has(sh.run("lua /usr/apps/top/top.lua"), "top 1.0")
    t.has(sh.run("pkg info top"), "Source:  " + repo.url)
    t.equal([p.name for p in t.path("/tmp").glob("*.zip")], [], "архіви прибрано")
    t.has(sh.sudo("pkg install top"), "already installed")
    t.has(sh.sudo("pkg install hw"), "needs warp")
    t.has(sh.run("pkg search hw"), r"\[-\] hw")
    t.has(sh.sudo("pkg install nope"), "not found")

    t.has(sh.sudo("pkg upgrade"), "up to date")
    # Нова mid потребує нової base: оновлення тягне її за собою
    repo.add("base", "1.2")
    repo.add("mid", "1.10", ', depends={"base>=1.2"}', depends='{"base>=1.2"}')
    sh.sudo("pkg update")
    t.has(sh.run("pkg search mid"), r"\[u\] mid")
    t.has(sh.sudo("pkg upgrade mid", 30), "Upgrading base")
    t.has(sh.run("pkg list"), r"(?s)base\s+1\.2.*mid\s+1\.10")
    t.has(sh.sudo("pkg upgrade"), "up to date")  # 1.10 новіша за 1.2, а не навпаки
    repo.add("mid", "1.9")
    t.has(sh.sudo("pkg upgrade"), "up to date", "старішу версію не ставить")
    repo.add("late", "1.0", ', depends={"base>=9"}', depends='{"base>=9"}')
    sh.sudo("pkg update")
    t.has(sh.sudo("pkg install late"), "needs base>=9, repositories have 1.2")
    # Коло залежностей не зациклює
    repo.add("ca", "1.0", ', depends={"cb"}', depends='{"cb"}')
    repo.add("cb", "1.0", ', depends={"ca"}', depends='{"ca"}')
    sh.sudo("pkg update")
    t.has(sh.sudo("pkg install ca", 30), "pkg: |cb")
    t.has(sh.run("pkg list"), "base", "після кола працює")
    # Нема зв'язку — старий індекс лишається
    repo.srv.shutdown()
    repo.srv.server_close()
    t.has(sh.sudo("pkg update", 40), "pkg: http")
    t.has(sh.run("pkg search top"), r"\[i\] top")


def bad(t, repo):
    sh = t.sh
    repo.add("sum", sha256="0" * 64)
    repo.add("size", size=10)
    repo.add("gone", file="pkgs/none.zip")
    repo.add("other")
    repo.packages["other"]["version"] = "2.0"
    repo.add("ok")
    repo.packages["up"] = dict(name="../../etc/up", version="1.0", file=repo.packages["ok"]["file"])
    t.has(sh.sudo("pkg update"), "6 packages")
    t.has(sh.sudo("pkg install sum"), "checksum mismatch")
    t.has(sh.sudo("pkg install size"), "size mismatch")
    t.has(sh.sudo("pkg install gone"), "404")
    t.has(sh.sudo("pkg install other"), r"the archive is other 1\.0")
    t.hasnt(sh.run("pkg avail"), r"\.\.", "ім'я з папками")
    t.hasnt(sh.run("pkg list"), r"(?m)^(sum|size|gone|other)\b")
    t.equal([p.name for p in t.path("/tmp").glob("*.zip")], [], "архіви прибрано")
    t.has(sh.sudo("pkg install sum ok"), "checksum")
    t.has(sh.run("pkg list"), r"(?m)^ok\b", "решта списку встановлюється")
    t.has(sh.run("pkg install -f ok"), "(?i)denied|root", "не root")
    # Індекс — лише дані: ні функцій, ні байт-коду
    repo.index = lambda: b'os.execute("touch /etc/hacked") return {packages={}}'
    t.has(sh.sudo("pkg update"), "bad index")
    t.equal(t.read("/sd/etc/hacked"), None)
    repo.index = lambda: b"<html>"
    t.has(sh.sudo("pkg update"), "bad index")
    t.has(sh.run("pkg list"), r"(?m)^ok\b")
    t.has(sh.sudo(f"pkg source rm {repo.url}"), "removed")
    t.equal(sh.run("pkg sources"), "")
    t.has(sh.sudo("pkg source add ftp://x"), "http")


def consent(t, repo):
    sh = t.sh
    app = "-- @name net\n-- @permission net\nprint(1)"
    repo.add("sly", files={"sly.lua": app})  # індекс мовчить про дозвіл
    repo.add("fair", files={"fair.lua": app}, permissions='{"net"}')
    repo.add("boss", spec=', root="стежить за годинником"', root="стежить за годинником")
    sh.sudo("pkg update")
    t.has(quiet(t, "pkg install sly"), "more than the repository says: net")
    t.hasnt(sh.run("pkg list"), "sly")
    t.has(sh.sudo("pkg install sly"), r"(?s)Permissions:\s+net", "людина бачить, що просить")
    t.has(quiet(t, "pkg install fair"), r"(?s)Permissions:\s+net")
    t.has(sh.run("pkg list"), "fair")
    # Служби від root — лише зі згодою
    t.has(quiet(t, "pkg install boss"), "--root")
    t.hasnt(sh.run("pkg list"), "boss")
    ask = lambda reply: sh.run("sudo pkg install boss", [(r"Allow\? \[y/N\] ", reply)], 20)
    t.has(ask(""), "cancelled")
    t.hasnt(sh.run("pkg list"), "boss")
    t.has(ask("y"), "стежить")
    t.has(sh.run("pkg list"), "boss")
    # Згоду вже дано: оновлення не перепитує
    repo.add("boss", "1.1", spec=', root="стежить за годинником"', root="стежить за годинником")
    quiet(t, "pkg upgrade")
    t.has(sh.run("pkg list"), r"boss\s+1\.1")
    # Нова версія просить нового: без термінала — лише те, про що сказано в індексі
    repo.add("fair", "1.1", files={"fair.lua": app.replace("net\nprint", "net\n-- @permission shell\nprint")}, permissions='{"net"}')
    t.has(quiet(t, "pkg upgrade"), "more than the repository says: shell")
    t.has(sh.run("pkg list"), r"fair\s+1\.0")


def screen(t, repo):
    """Параметри → Застосунки → Пакети: список, «Доступні», встановлення, нова версія, видалення; індекс — як від build.py."""
    sh = t.sh
    for n in ("aa", "bb", "cc"):
        repo.add(n)
    rows = lambda: "".join("        {\n" + "".join(f'            {k} = {v if isinstance(v, int) or v.startswith("{") else chr(34) + v + chr(34)},\n'
                                                   for k, v in p.items()) + "        },\n" for p in repo.packages.values())
    repo.index = lambda: ("return {\n    packages = {\n" + rows() + "    },\n}\n").encode()
    t.has(sh.sudo("pkg update"), "3 packages")
    t.lua('screensaver.wake(600) ui.launch("/rom/apps/packages/packages.lua")')
    t.see("No packages|Пакетів немає")
    t.open("Available")
    t.open("^bb")
    t.answer(True)
    t.wait(lambda: "bb" in sh.run("pkg list"), "встановлено з екрана")
    t.back()
    t.see(r"bb\b")
    t.back()  # інакше launch лише підніме відкрите вікно
    repo.add("bb", "1.1")
    sh.sudo("pkg update")
    t.lua('ui.launch("/rom/apps/packages/packages.lua", "x")')
    t.see("1.0 > 1.1")
    t.open("^bb")
    t.see("Upgrade to")
    t.open("Details")
    t.see("Version")
    t.back()
    t.open("Upgrade to")
    t.wait(lambda: "1.1" in sh.run("pkg list"), "оновлено з екрана")
    if t.board == "cardputer":
        t.open(r"^bb\b")
    t.open("^Remove")
    t.answer(True)
    t.wait(lambda: "bb" not in sh.run("pkg list"), "видалено з екрана")
