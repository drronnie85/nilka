"""Розклад (cron), фонові задачі, кілька сеансів telnet, ^C."""
import socket
import time

VARIANTS = ("cron", "telnet")


def run(t, part):
    {"cron": cron, "telnet": telnet}[part](t)


def cron(t):
    sh = t.sh
    t.write("/tmp/tab", """# коментар
WHO=світ
* * * * *  echo "$WHO $USER $(pwd)" >> /tmp/min.txt
*/7 0-23 * * 0-7  echo x >> /tmp/seven.txt
0 0 31 2 *  touch /tmp/never.txt
@reboot  echo up >> /tmp/boot.txt
""")
    sh.sudo("crontab /tmp/tab")
    t.has(sh.run("crontab -r"), "(?i)denied|root|can.t", "не root")
    t.has(sh.run("service"), r"cron.*4 entries")
    t.has(sh.sudo("crontab -l"), "WHO=світ")
    t.restart()
    t.wait(lambda: t.read("/tmp/boot.txt") == "up\n", "@reboot", 15)
    t.wait(lambda: t.read("/tmp/min.txt"), "щохвилини", 135)
    t.equal(t.read("/tmp/min.txt").split("\n")[0], "світ root /")
    t.equal(t.read("/tmp/never.txt"), None)
    t.equal(t.read("/tmp/boot.txt"), "up\n", "@reboot — раз на старт")
    t.sh.sudo("crontab -r")
    t.has(t.sh.run("service"), r"cron.*no /etc/crontab")


def telnet(t):
    sh = t.sh
    # Фонова задача переживає команду, видно в ps, kill її зупиняє
    sh.run("(sleep 30; echo late > /tmp/late.txt) &")
    out = sh.run("ps")
    t.has(out, "sleep 30")
    sh.run("cd /tmp; X=5; echo $X > bg.txt &")
    t.wait(lambda: t.read("/tmp/bg.txt") == "5\n", "фонова команда бачить змінні й папку")
    pid = [l.split() for l in out.split("\n") if "sleep 30" in l][0]
    num = next(x for x in pid if x.isdigit())
    sh.run("kill " + num)
    t.wait(lambda: "sleep 30" not in sh.run("ps"), "kill зупинив")
    t.equal(t.read("/tmp/late.txt"), None)

    # ^C перериває, сеанс живий
    sh._send("sleep 20; echo NOT")
    time.sleep(0.5)
    at = time.time()
    sh.sock.sendall(b"\x03")
    sh.run("")
    t.equal(sh.run("echo alive"), "alive")
    t.check(time.time() - at < 5, "^C діє одразу")

    # Три сеанси незалежні, четвертому — відмова, а місце звільняється
    t.lua('users.add("bob") users.set_password("bob", "bob") users.add("eva") users.set_password("eva", "eva")')
    bob, eva = t.login("bob", "bob"), t.login("eva", "eva")
    bob.run("cd /tmp; V=bob")
    t.equal(eva.run("echo [$V]; whoami"), "[]\neva")
    t.has(sh.run("who"), "(?s)bob.*eva|eva.*bob")
    s = socket.create_connection(("127.0.0.1", t.port(23)), 5)
    s.settimeout(5)
    got = b""
    try:
        while b"\n" not in got:
            more = s.recv(200)
            if not more:
                break
            got += more
    except TimeoutError:
        pass
    s.close()
    t.check(b"too many sessions" in got, f"четвертий сеанс: {got!r}")
    bob.sock.close()
    del t.sessions["bob"]
    time.sleep(1.5)
    t.equal(t.login("bob", "bob").run("echo [$V]"), "[]", "новий сеанс — чистий")
