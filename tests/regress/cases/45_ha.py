"""Home Assistant: пакет ha проти вигаданого сервера — вхід, кімнати, перемикання, вибране, подробиці, оновлення у фоні, вихід.
Шаблони Jinja2 сервер не виконує (перевірено на справжньому HA) — відповідає готовими рядками."""
import http.server
import io
import json
import pathlib
import re
import socket
import threading
import time
import urllib.parse
import zipfile

BOARDS = ("knob", "cardputer", "lilka")
SRC = pathlib.Path(__file__).resolve().parents[4] / "nilka_pkgs" / "packages" / "ha"


class Ha(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *a):
        pass

    def do_POST(self):
        s = self.server
        body = self.rfile.read(int(self.headers.get("Content-Length") or 0)).decode()
        s.log.append((self.path, body))
        code, out = 200, {}
        if self.path.startswith("/auth/login_flow"):
            q = json.loads(body)
            if self.path == "/auth/login_flow":
                assert q["handler"] == ["homeassistant", None] and q["redirect_uri"] == q["client_id"], q
                out = {"type": "form", "flow_id": "f1", "handler": q["handler"], "step_id": "init", "errors": {}}
            elif "code" in q:
                out = {"type": "create_entry", "result": "c0de"} if q["code"] == "123456" else {"type": "form", "step_id": "mfa"}
            elif q["password"] == 'pa"ss\\1':
                out = {"type": "form", "flow_id": "f1", "step_id": "mfa", "errors": {}}
            else:
                out = {"type": "form", "flow_id": "f1", "step_id": "init", "errors": {"base": "invalid_auth"}}
        elif self.path == "/auth/token":
            q = dict(urllib.parse.parse_qsl(body))
            if s.revoked:
                code, out = 400, {"error": "invalid_grant"}
            else:
                out = {"access_token": "acc", "token_type": "Bearer", "expires_in": 1800}
                if q["grant_type"] == "authorization_code":
                    assert q["code"] == "c0de", q
                    out["refresh_token"] = "r/e+f"
                else:
                    assert q["refresh_token"] == "r/e+f", q
        elif self.path == "/auth/revoke":
            s.revoked = True
        elif self.headers.get("Authorization") != "Bearer acc" or self.headers.get("Content-Type") != "application/json":
            code = 401
        elif self.path == "/api/template":
            out = self.template(json.loads(body)["template"])
        elif self.path.startswith("/api/services/"):
            d, what = self.path.split("/")[-2:]
            q = json.loads(body)
            s.calls.append((d, what, q))
            if what == "toggle":
                s.st[q["entity_id"]] = "off" if s.st[q["entity_id"]] == "on" else "on"
            out = [{"entity_id": q["entity_id"], "junk": "x" * 20000}]
        out = out.encode() if isinstance(out, str) else json.dumps(out).encode()
        self.send_response(code)
        self.send_header("Content-Length", str(len(out)))
        self.end_headers()
        self.wfile.write(out)

    def template(self, t):
        s = self.server

        def row(e):
            return f"{e}\t{s.st[e]}\t{'80%' if e == 'light.sofa' and s.st[e] == 'on' else ''}\t{s.names[e]}\n"

        if "{% set e='" in t:
            e = re.search(r"set e='([^']+)'", t)[1]
            return f"state={s.st[e]}\nname={s.names[e]}\nbrightness=204\nsupported_color_modes=color_temp\trgb\nmin_color_temp_kelvin=2202\nmax_color_temp_kelvin=6535"
        fav = "".join(row(e) for e in re.findall(r"'(\w+\.\w+)'", (re.search(r"for e in (\[[^]]*\]) %\}\{\{row", t) or ["", ""])[1]))
        if "macro room" in t:
            return fav + "@\tliving\t40\t1\tВітальня\n@\t\t1\t0\t"
        if "area_entities('living')" in t:
            a, b = map(int, re.search(r"loop.index>=(\d+) and loop.index<=(\d+)", t).groups())
            return f"#{len(s.st)}\n" + "".join(row(e) for e in list(s.st)[a - 1:b])
        return fav


def run(t):
    ha = http.server.ThreadingHTTPServer(("0.0.0.0", 0), Ha)
    ha.log, ha.calls, ha.revoked = [], [], False
    ha.st = {"light.sofa": "on", "switch.kettle": "off", "scene.movie": "unknown", **{f"switch.s{i}": "off" for i in range(37)}}
    ha.names = {e: {"light.sofa": "Диван", "switch.kettle": "Чайник", "scene.movie": "Кіно"}.get(e, e) for e in ha.st}
    ha.handle_error = lambda *a: None  # симулятор рве з'єднання наприкінці
    threading.Thread(target=ha.serve_forever, daemon=True).start()
    z = io.BytesIO()
    with zipfile.ZipFile(z, "w", zipfile.ZIP_DEFLATED) as f:
        for p in sorted(SRC.rglob("*")):
            if p.is_file():
                f.write(p, p.relative_to(SRC).as_posix())
    t.write("/sd/ha.zip", z.getvalue())
    out = t.sh.sudo("pkg install -f /sd/ha.zip", 40)
    t.has(t.sh.run("pkg list"), r"(?m)^ha\b", out)
    t.sh.run("perm dev /usr/apps/ha")
    t.sh.sudo("perm -u nilka allow ha net")
    t.lua("screensaver.wake(600)")
    t.lua('ui.launch("/usr/apps/ha/ha.lua")')
    # localhost застосункам з пакетів заборонено — адреса комп'ютера в мережі
    u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    u.connect(("192.0.2.1", 9))
    addr = f"{u.getsockname()[0]}:{ha.server_address[1]}"
    u.close()
    t.see("address")
    for _ in range(25):
        t.sim("kbd 2a")  # Backspace: типова адреса
    t.enter(addr)
    t.see("User name")
    t.enter("me")
    t.see("Password")
    t.enter("wrong")
    t.see("Wrong user name")
    t.open("OK$")
    t.see("User name")
    t.sim("kbd 28")
    t.see("Password")
    t.enter('pa"ss\\1')
    t.see("authenticator")
    t.enter("123456")
    t.see("Вітальня")
    t.shot("home")
    t.see("No favorites")
    t.see("No room")
    account = t.sh.sudo("cat /home/nilka/appdata/usr/apps/ha/ha/account || find /home/nilka/appdata | grep account")
    t.hasnt(account, "ss")
    # кімната: дотик перемикає, решта — на другій сторінці чи нижче
    t.open("Вітальня")
    t.see("Чайник")
    t.shot("room")
    t.open("Чайник")
    t.wait(lambda: ("switch", "toggle", {"entity_id": "switch.kettle"}) in ha.calls, "перемикання")
    t.equal(ha.st["switch.kettle"], "on")
    t.open("Кіно")
    t.wait(lambda: any(c[1] == "turn_on" and c[2] == {"entity_id": "scene.movie"} for c in ha.calls), "сцена")
    # хтось інший вимкнув світло — видно за кілька секунд
    t.see("80%")
    ha.st["light.sofa"] = "off"
    t.gone("80%", 12)
    # подробиці: колірна температура, вибране
    t.menu("Диван")
    t.see("Brightness")
    t.shot("light")
    t.open("Add to favorites")
    t.see("Remove from favorites")
    t.back()
    t.see("Чайник")
    if t.board == "cardputer":
        t.open("More")
        t.see("switch.s17")
        t.back()
        t.see("Чайник")
    t.back()
    t.see("Диван")
    t.shot("favorites")
    t.back()
    # удруге — без входу; доступ скасовано в HA — просить увійти
    n = len(ha.log)
    t.lua('ui.launch("/usr/apps/ha/ha.lua")')
    t.see("Диван")
    t.hasnt(str(ha.log[n:]), "login_flow")
    t.open("Account")
    t.open("Sign out")
    t.answer(True)
    t.see("address")
    t.check(ha.revoked, "токен відкликано")
    t.back()
    ha.shutdown()
