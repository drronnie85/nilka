"""SSH-клієнт: ключ хоста, вхід паролем і ключем, код виходу, stdin, великий вивід, термінал, збережені хости й застосунок;
RSA та ключі з паролем; scp і sftp."""
import pathlib
import re
import shutil
import subprocess
import tempfile
import time

VARIANTS = ("command", "app", "keys", "files")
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
    known_as = "127.0.0.1" if port == 22 else f"[127.0.0.1]:{port}"  # 22 — на самому пристрої
    # незнайомий хост: відмова, згода, далі не питає
    t.has(t.sh.run(f"{ssh} {host} whoami", [(r"yes/no\)\? $", "no")], 20), "not accepted")
    out = t.sh.run(f"{ssh} {host} whoami; echo code $?", [(r"yes/no\)\? $", "yes"), (PASS, "nilka")], 20)
    t.has(out, "nilka\ncode 0")
    t.has(t.read("/home/nilka/.ssh/known_hosts"), rf"^{re.escape(known_as)} ssh-ed25519 ")
    t.has(t.sh.run(f"{ssh} {host} true; echo code $?", [(PASS, "bad1"), (PASS, "nilka")], 20), "again[^$]*code 0", "друга спроба")
    # свій ключ
    t.has(t.sh.run("ssh-keygen"), "SHA256:")
    t.has(t.sh.run("ssh-keygen"), "already exists")
    t.has(t.sh.run("ssh-keygen -y"), "^ssh-ed25519 AAAA")
    keys = "cat .ssh/authorized_keys 2>/dev/null | wc -l"
    had = int(t.sh.run(keys))  # на пристрої там уже ключ самого стенда
    t.has(t.sh.run(f"ssh-copy-id -p {port} {host}", [(PASS, "nilka")], 20), "Key added")
    t.has(t.sh.run(f"ssh-copy-id -p {port} {host}", timeout=20), "Key added", "удруге — вже за ключем")
    t.equal(int(t.sh.run(keys)), had + 1, "ключ записано один раз")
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
    t.has(t.sh.run(f"ssh-keygen -R '{known_as}'"), "forgotten")
    t.equal(t.sh.run("ssh -o StrictHostKeyChecking=accept-new me whoami", timeout=20), "nilka")
    # термінал: ^C перериває команду там, а не ssh; ~. — обрив
    s = t.fresh()
    if not hasattr(s, "sock"):  # на пристрої — USB-консоль, не telnet
        return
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


def keys(t):
    port = server(t)
    t.write("/home/nilka/.ssh/config", f"Host me\n  HostName 127.0.0.1\n  Port {port}\n  User nilka\n")
    t.sh.run("ssh -o StrictHostKeyChecking=accept-new me true", [(PASS, "nilka")], 20)
    kg, tmp = shutil.which("ssh-keygen"), pathlib.Path(tempfile.mkdtemp())
    try:
        # (назва, прапорці, пароль)
        for name, how, pw in (("rsa", "-t rsa -b 3072", ""), ("rsa_pw", "-t rsa -b 2048", "s3cret"), ("ed_pw", "-t ed25519 -a 24", "s3cret"),
                              ("ec_cbc", "-t ecdsa -b 256 -Z aes256-cbc", "s3cret")):
            subprocess.run([kg, "-q", *how.split(), "-N", pw, "-C", f"key {name}", "-f", str(tmp / name)], check=True)
            pub = (tmp / f"{name}.pub").read_text().strip()
            path = f"/home/nilka/.ssh/{name}"
            t.write(path, (tmp / name).read_text())
            t.write(path + ".pub", pub + "\n")
            t.equal(t.sh.run(f"ssh-keygen -y -f {path}").strip(), pub, name)
            size, print_ = subprocess.run([kg, "-l", "-f", str(tmp / name)], capture_output=True, text=True).stdout.split()[:2]
            t.has(t.sh.run(f"ssh-keygen -l -f {path}"), re.escape(f"{size} {print_}"))
            # сервер ключа не знає — пароля ключа не питати
            t.write("/home/nilka/.ssh/authorized_keys", "# порожньо\n")
            t.hasnt(t.sh.run(f"ssh -i {path} me whoami", [(PASS, "nilka")], 20), "Passphrase", name)
            t.write("/home/nilka/.ssh/authorized_keys", pub + "\n")
            ask = [("Passphrase for [^:]*: ?$", "wrong"), ("Passphrase for [^:]*: ?$", pw)] if pw else []
            out = t.sh.run(f"ssh -i {path} me whoami; echo code $?", ask, 30)
            t.has(out, r"(^|\n|key\.\.\.)nilka\ncode 0", name)
            if pw:
                t.has(out, "Wrong passphrase")
        # наш ssh-keygen: пароль поставити, прочитати на комп'ютері, зняти
        for name in ("rsa", "ed_pw", "ec_cbc"):
            path = f"/home/nilka/.ssh/{name}"
            old = "" if name == "rsa" else "-P s3cret"
            t.has(t.sh.run(f"ssh-keygen -p {old} -N 'new pass' -f {path}", timeout=20), "changed")
            (tmp / "back").write_bytes(t.read(path).encode())
            y = subprocess.run([kg, "-y", "-P", "new pass", "-f", str(tmp / "back")], capture_output=True, text=True)
            t.equal(y.stdout.split()[:2], (tmp / f"{name}.pub").read_text().split()[:2], f"{name}: {y.stderr}")
            t.has(t.sh.run(f"ssh-keygen -p -N x -f {path}", [("Old passphrase: ?$", "bad")], 20), "wrong passphrase")
            out = t.sh.run(f"ssh-keygen -p -f {path}", [("Old passphrase: ?$", "new pass"), (r"none\): ?$", ""), ("Again: ?$", "")], 20)
            t.has(out, "removed")
            (tmp / "back").write_bytes(t.read(path).encode())
            y = subprocess.run([kg, "-y", "-P", "", "-f", str(tmp / "back")], capture_output=True, text=True)
            t.equal(y.stdout.strip(), (tmp / f"{name}.pub").read_text().strip(), f"{name} без пароля: {y.stderr}")
    finally:
        shutil.rmtree(tmp)


def files(t):
    port = server(t)
    t.sh.run("ssh-keygen -q; cat .ssh/id_ed25519.pub > .ssh/authorized_keys; mkdir -p here/sub there")
    t.write("/home/nilka/.ssh/config", f"Host me\n  HostName 127.0.0.1\n  Port {port}\n  User nilka\n")
    t.sh.run("ssh -o StrictHostKeyChecking=accept-new me true", timeout=20)
    t.sh.run("seq 1 60000 > here/big; echo one > here/a.txt; echo two > 'here/b c.txt'; : > here/empty; echo in > here/sub/in.txt")
    sums = "find . -type f | sort | while read f; do md5sum \"$f\"; done; cd"
    want = t.sh.run(f"cd here; {sums}")
    t.check(want.count("\n") == 4, want)
    code = "; echo code $?"
    # туди й назад, папкою
    t.has(t.sh.run("scp -r here me:there" + code, timeout=40), "code 0")
    t.equal(t.sh.run(f"cd there/here; {sums}"), want, "папка туди")
    t.has(t.sh.run("scp -rq me:there/here back" + code, timeout=40), "code 0")
    t.equal(t.sh.run(f"cd back; {sums}"), want, "папка назад")
    t.sh.run("mkdir into; scp -r me:there/here into", timeout=40)
    t.equal(t.sh.run(f"cd into/here; {sums}"), want, "у наявну папку")
    # один файл: нове ім'я, папка, маска, ~, вміст поточної папки
    t.sh.run("scp me:here/a.txt x.txt; scp x.txt me:~/y.txt; scp 'me:here/*.txt' into; cd here; scp a.txt me:; cd", timeout=40)
    t.equal(t.sh.run("cat x.txt y.txt a.txt into/a.txt 'into/b c.txt'"), "one\none\none\none\ntwo")
    t.sh.run("mkdir dot; cd here/sub; scp -r . me:dot; cd", timeout=20)
    t.equal(t.sh.run("ls dot"), "in.txt")
    # помилки
    t.has(t.sh.run("scp me:nope ." + code, timeout=20), "nope: no such file[^$]*code 1")
    t.has(t.sh.run("scp nope me:" + code, timeout=20), "nope: no such file[^$]*code 1")
    t.has(t.sh.run("scp me:here ." + code, timeout=20), "is a directory[^$]*code 1")
    t.has(t.sh.run("scp me:here/a.txt here/a.txt nodir" + code, timeout=20), "one side[^$]*code 1")
    t.has(t.sh.run("scp 'me:here/*.txt' nodir" + code, timeout=20), "no such directory[^$]*code 1")
    t.has(t.sh.run("scp 'me:here/*.zip' ." + code, timeout=20), "no match[^$]*code 1")
    t.has(t.sh.run("scp x.txt me:/proc/version" + code, timeout=20), "code 1")
    # команди з конвеєра
    t.has(t.sh.run("echo 'cd here\nls' | sftp me" + code, timeout=20), r"a\.txt[^$]*code 0")
    t.has(t.sh.run("echo 'get nope' | sftp me" + code, timeout=20), "code 1")
    # sftp: з термінала
    s = t.fresh()
    if not hasattr(s, "sock"):  # на пристрої — USB-консоль, не telnet
        return
    s._send("sftp me")
    prompt = re.compile(r"sftp> $")
    s._until(prompt, 15)

    def do(cmd, wait=15):
        s._send(cmd)
        return s._until(prompt, wait)

    t.has(do("pwd"), "/home/nilka")
    t.has(do("cd here"), "sftp>")
    t.has(do("ls"), r"a\.txt\n[^$]*b c\.txt\n[^$]*sub/")
    t.has(do("ls -l *.txt"), r"4 [^\n]*a\.txt")
    t.has(do("lcd /tmp"), "sftp>")
    do('get "b c.txt" got.txt')
    do("mkdir new")
    do("put got.txt new")
    do("rename new/got.txt new/n.txt")
    t.has(do("ls new"), "n.txt")
    t.has(do("rmdir new"), "new: ")
    do("rm new/*")
    do("rmdir new")
    t.hasnt(do("ls"), "new")
    t.has(do("cd /nowhere"), "no such directory")
    t.has(do("what"), "unknown command")
    s._send("exit")
    s._until(re.compile(r"\$ $"), 8)
    t.equal(s.run("cat /tmp/got.txt; echo $?"), "two\n0")


def run(t, part):
    {"command": command, "app": app, "keys": keys, "files": files}[part](t)
