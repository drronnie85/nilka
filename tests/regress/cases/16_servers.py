"""Сервери: FTP, Web, SSH/scp — права користувача, чужі домашні й паролі закриті, обрив після невдалих паролів."""
import base64
import ftplib
import io
import subprocess
import time
import urllib.error
import urllib.request

VARIANTS = ("ftp", "web", "ssh")


def ftp(t):
    t.sh.sudo("service ftp start")
    t.write("/home/bob/private.txt", "bob")
    f = ftplib.FTP()
    t.wait(lambda: "ftp" in t.sh.run("service"), "ftp")
    f.connect("127.0.0.1", t.port(21), 5)
    f.login("nilka", "nilka")
    data = bytes(range(256)) * 400
    f.storbinary("STOR /sd/файл.bin", io.BytesIO(data))
    got = io.BytesIO()
    f.retrbinary("RETR /sd/файл.bin", got.write)
    t.check(got.getvalue() == data, "туди й назад однаково")
    t.equal(f.size("/sd/файл.bin"), len(data))
    part = io.BytesIO()
    f.retrbinary("RETR /sd/файл.bin", part.write, rest=100000)
    t.check(part.getvalue() == data[100000:], "продовження завантаження")
    f.rename("/sd/файл.bin", "/sd/b.bin")
    f.mkd("/sd/dir")
    t.check("dir" in " ".join(f.nlst("/sd")), "папка в списку")
    f.rmd("/sd/dir")
    f.delete("/sd/b.bin")
    for path in ("/etc/shadow", "/home/bob/private.txt", "/sd/etc./shadow", "/sd/backup"):
        got = io.BytesIO()
        try:
            f.retrbinary("RETR " + path, got.write)
        except ftplib.all_errors:
            pass
        t.equal(got.getvalue(), b"", path)
    for path in ("/etc/x", "/usr/x", "/sd/usr/x", "/home/bob/x", "/rom/x", "/../x"):
        try:
            f.storbinary("STOR " + path, io.BytesIO(b"1"))
        except ftplib.all_errors:
            continue
        t.check(path == "/../x", f"записав у {path}")
    f.quit()
    for i in range(6):
        g = ftplib.FTP()
        time.sleep(0.6)  # один клієнт: попередній сеанс закривається не миттю
        g.connect("127.0.0.1", t.port(21), 5)
        try:
            g.login("nilka", "bad%d" % i if i < 5 else "nilka")
            t.check(i < 0, "правильний пароль під час блокування")
        except ftplib.all_errors:
            pass
        g.close()


def web(t):
    t.lua('users.add("bob") users.set_password("bob", "bob")')
    t.sh.sudo("service web start")
    base = f"http://127.0.0.1:{t.port(80)}"

    def get(path, user=None, password="", method="GET", data=None, headers={}):
        r = urllib.request.Request(base + path, data=data, method=method, headers=dict(headers))
        if user:
            r.add_header("Authorization", "Basic " + base64.b64encode(f"{user}:{password}".encode()).decode())
        try:
            with urllib.request.urlopen(r, timeout=5) as a:
                return a.status, a.read()
        except urllib.error.HTTPError as e:
            return e.code, e.read()

    def up():
        try:
            return get("/")[0]
        except OSError:
            return 0
    t.wait(up, "web")
    t.equal(get("/")[0], 401, "без пароля")
    t.equal(get("/", "root", "no")[0], 401)
    status, page = get("/", "root", "nilka")
    t.equal(status, 200)
    t.check(b"<html" in page.lower(), "сторінка")
    t.equal(get("/", "bob", "bob")[0], 200)
    t.equal(get("/screenshot.png", "bob", "bob")[0], 403, "чужий екран")
    t.equal(get("/update", "bob", "bob", "POST", b"x")[0], 403, "прошивка — лише root")
    status, png = get("/screenshot.png", "root", "nilka")
    t.check(status == 200 and png[:4] == b"\x89PNG", "знімок екрана")
    t.equal(get("/no/such", "root", "nilka")[0], 404)
    t.check(get("/update", "root", "nilka", "POST", b"garbage", {"Origin": "http://evil.example"})[0] >= 400, "чужий сайт")


def ssh(t):
    key = t.work / "id"
    subprocess.run(["ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-f", str(key)], check=True)
    t.write("/home/nilka/.ssh/authorized_keys", (t.work / "id.pub").read_text())
    t.sh.sudo("service ssh start")
    opts = ["-i", str(key), "-o", "StrictHostKeyChecking=no", "-o", f"UserKnownHostsFile={t.work / 'known'}", "-o", "BatchMode=yes",
            "-o", "ConnectTimeout=8", "-F", "none"]

    def ex(cmd, user="nilka"):
        r = subprocess.run(["ssh", *opts, "-p", str(t.port(22)), f"{user}@127.0.0.1", cmd], capture_output=True, timeout=25,
                           stdin=subprocess.DEVNULL)
        return r.stdout.decode("utf-8", "replace").replace("\r", "").strip(), r.returncode, r.stderr.decode("utf-8", "replace")
    t.wait(lambda: ex("whoami")[0] == "nilka", "вхід за ключем", 25)
    t.equal(ex("false")[1], 1, "код виходу")
    t.equal(ex("printf 'a\\nb\\n' | wc -l")[0], "2")
    t.equal(ex("whoami", "root")[0], "", "чужий ключ до root не пускає")
    t.hasnt(ex("cat /etc/shadow")[0], r"\$5\$")
    src = t.work / "big.bin"
    data = bytes(range(251)) * 2000
    src.write_bytes(data)
    subprocess.run(["scp", "-O", *opts, "-P", str(t.port(22)), src.name, "nilka@127.0.0.1:/home/nilka/big.bin"], cwd=t.work, check=True, timeout=30,
                   capture_output=True)
    t.check(t.path("/home/nilka/big.bin").read_bytes() == data, "scp туди")
    subprocess.run(["scp", *opts, "-P", str(t.port(22)), "nilka@127.0.0.1:/home/nilka/big.bin", "back.bin"], cwd=t.work, check=True,
                   timeout=30, capture_output=True)
    t.check((t.work / "back.bin").read_bytes() == data, "sftp назад")


def run(t, part):
    {"ftp": ftp, "web": web, "ssh": ssh}[part](t)
