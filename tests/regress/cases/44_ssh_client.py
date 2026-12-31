"""SSH-клієнт: ключ хоста, вхід паролем і ключем, код виходу, stdin, великий вивід, термінал, збережені хости й застосунок."""
import re
import time

VARIANTS = ("command", "app")
BOARDS = ("knob", "cardputer")
PASS = r"password: ?$"


def server(t):
    t.sh.sudo("service ssh start")
    t.wait(lambda: "ssh" in t.sh.run("netstat -l; service | grep ssh"), "ssh")
    time.sleep(1.5)
    return t.port(22)


def command(t):
    port = server(t)
    ssh, host = f"ssh -p {port}", "nilka@127.0.0.1"
    # незнайомий хост: відмова, згода, далі не питає
    t.has(t.sh.run(f"{ssh} {host} whoami", [(r"yes/no\)\? $", "no")], 20), "not accepted")
    out = t.sh.run(f"{ssh} {host} whoami; echo code $?", [(r"yes/no\)\? $", "yes"), (PASS, "nilka")], 20)
    t.has(out, "nilka\ncode 0")
    t.has(t.read("/home/nilka/.ssh/known_hosts"), rf"^\[127\.0\.0\.1\]:{port} ssh-ed25519 ")
    t.has(t.sh.run(f"{ssh} {host} true; echo code $?", [(PASS, "bad1"), (PASS, "nilka")], 20), "again[^$]*code 0", "друга спроба")
    # свій ключ
    t.has(t.sh.run("ssh-keygen"), "SHA256:")
    t.has(t.sh.run("ssh-keygen"), "already exists")
    t.has(t.sh.run("ssh-keygen -y"), "^ssh-ed25519 AAAA")
    t.has(t.sh.run(f"ssh-copy-id -p {port} {host}", [(PASS, "nilka")], 20), "Key added")
    t.has(t.sh.run(f"ssh-copy-id -p {port} {host}", timeout=20), "Key added", "удруге — вже за ключем")
    t.equal(t.sh.run("wc -l < .ssh/authorized_keys").strip(), "1", "ключ записано один раз")
    # збережений хост
    t.write("/home/nilka/.ssh/config", f"# моє\nHost me\n  HostName 127.0.0.1\n  Port={port}\n  User nilka\n\nHost *\n  User nobody\n")
    t.equal(t.sh.run("ssh me 'echo a; exit 7'; echo $?", timeout=20), "a\n7")
    t.equal(t.sh.run("echo hello | ssh me cat", timeout=20), "hello", "stdin")
    t.sh.run("seq 1 30000 > /tmp/n")
    want = t.sh.run("md5sum < /tmp/n").split()[0]
    t.has(t.sh.run("ssh me cat /tmp/n | md5sum", timeout=40), want, "великий вивід")
    t.has(t.sh.run("cat /tmp/n | ssh me md5sum", timeout=40), want, "великий ввід")
    t.has(t.sh.run("ssh nobody@me true; echo $?", [(PASS, "x"), (PASS, "x"), (PASS, "x")], 25), r"denied[^$]*255")
    t.has(t.sh.run("ssh -p 1 127.0.0.1", timeout=20), "connect to 127.0.0.1 port 1")
    # ключ хоста змінився
    known = t.read("/home/nilka/.ssh/known_hosts")
    swap = "B" if known.rstrip()[-1] != "B" else "C"
    t.write("/home/nilka/.ssh/known_hosts", known.rstrip()[:-1] + swap + "\n")
    t.has(t.sh.run("ssh me whoami"), "HAS CHANGED")
    t.has(t.sh.run(f"ssh-keygen -R '[127.0.0.1]:{port}'"), "forgotten")
    t.equal(t.sh.run("ssh -o StrictHostKeyChecking=accept-new me whoami", timeout=20), "nilka")
    # термінал: ^C перериває команду там, а не ssh; ~. — обрив
    s = t.fresh()
    s._send("ssh me")
    s._until(re.compile(r"\$ $"), 15)
    s._send("sleep 30")
    time.sleep(0.5)
    s.sock.sendall(b"\x03")
    s._until(re.compile(r"\^C[^$]*\$ $"), 5)
    s._send("who | grep -c ssh")
    t.has(s._until(re.compile(r"\d\n[^\n]*\$ $"), 5), r"\n1\n")
    s._send("exit 5")
    s._until(re.compile(r"closed\.\n[^$]*\$ $"), 8)
    t.equal(s.run("echo $?"), "5")
    s._send("ssh me")
    s._until(re.compile(r"\$ $"), 15)
    s.sock.sendall(b"\r")
    time.sleep(0.4)
    s.sock.sendall(b"~.")
    s._until(re.compile(r"closed\.\n[^$]*\$ $"), 8)
    t.wait(lambda: "ssh 127" not in s.run("who"), "сеанс закрито")


def app(t):
    port = server(t)
    t.write("/home/nilka/.ssh/config", "# коментар\nHost old\n  HostName 10.0.0.9\n  Compression yes\n")
    t.lua('ui.launch("/rom/apps/ssh/ssh.lua")')
    t.see("old")
    t.open("Add a host")
    t.enter(f"nilka@127.0.0.1:{port}")
    t.see("127.0.0.1")
    text = t.read("/home/nilka/.ssh/config")
    t.has(text, "# коментар")
    t.has(text, "Compression yes")
    t.has(text, rf"Host 127\.0\.0\.1\n(    .*\n)*    Port {port}")
    t.menu("^127")
    t.open("Edit")
    t.open("^Name")
    t.enter(" pc")  # дописується до назви
    t.see("127.0.0.1-pc")
    t.back()
    t.menu("old")
    t.open("^Delete")
    t.answer(True)
    t.gone("old")
    t.hasnt(t.read("/home/nilka/.ssh/config"), "Compression")
    t.open("My key")
    t.open("Create a key")
    t.see("Show the public key")
    t.back()
    t.sh.run("cp .ssh/id_ed25519.pub .ssh/authorized_keys")
    t.sh.run("ssh -o StrictHostKeyChecking=accept-new 127.0.0.1-pc true", timeout=20)
    t.open("127.0.0.1-pc")
    t.wait(lambda: re.search(r"ssh 127", t.sh.run("who")), "сеанс із застосунку", 15)
    t.shot("terminal")
    t.sim("type exit")
    t.sim("kbd 28")
    t.wait(lambda: "ssh 127" not in t.sh.run("who"), "вихід")
    time.sleep(1.5)
    t.shot("closed")
    t.check(not any("Add a host" in str(x) for x in t.labels()), "термінал закрився, не дочекавшись клавіші")
    t.sim("kbd 28")
    t.see("Add a host")


def run(t, part):
    {"command": command, "app": app}[part](t)
