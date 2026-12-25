"""zip/unzip: розпакування потоком (файл більший за пам'ять), пошкоджений архів не псує наявне, «бомба»."""
import hashlib
import io
import random
import struct
import zipfile


def pack(files, method=zipfile.ZIP_DEFLATED):
    b = io.BytesIO()
    with zipfile.ZipFile(b, "w", method) as z:
        for name, data in files.items():
            z.writestr(name, data)
    return b.getvalue()


def run(t):
    sh = t.sh
    rnd = random.Random(1)
    text = "".join(rnd.choice(("lua ", "nilka ", "екран ", "\n", "0123")) for _ in range(20000)).encode()
    big = b"nilka 0123456789\n" * 600000  # 10 МБ, в архіві — десятки КБ
    t.write("/tmp/a.zip", pack({"d/text.txt": text, "d/empty": b"", "d/big.txt": big}))
    t.hasnt(sh.run("unzip -t /tmp/a.zip", timeout=90), "damaged|error|too big")
    sh.run("mkdir -p /tmp/z && unzip -q -d /tmp/z /tmp/a.zip d/text.txt d/empty", timeout=60)
    t.has(sh.run("md5sum /tmp/z/d/text.txt"), hashlib.md5(text).hexdigest())
    t.has(sh.run("wc -c /tmp/z/d/empty"), r"^\s*0\b")
    # Туди й назад: стиснене самою nilka
    sh.run("cd /tmp/z && zip -q -r /tmp/b.zip d && mkdir -p /tmp/y && unzip -q -d /tmp/y /tmp/b.zip; cd", timeout=60)
    t.has(sh.run("md5sum /tmp/y/d/text.txt"), hashlib.md5(text).hexdigest())
    # Пошкоджено байт стиснених даних: помилка, а наявний файл цілий
    raw = bytearray(pack({"text.txt": text}))
    raw[30 + 8 + 2000] ^= 0x55
    t.write("/tmp/bad.zip", bytes(raw))
    t.write("/tmp/z/text.txt", "old\n")
    t.has(sh.run("unzip -o -d /tmp/z /tmp/bad.zip; echo status $?", timeout=30), "unzip: text.txt: ", "про пошкодження сказано")
    t.equal(sh.run("cat /tmp/z/text.txt").strip(), "old", "наявний файл цілий")
    t.has(sh.run("unzip -t /tmp/bad.zip"), "1 of 1 files are damaged")
    # «Бомба»: заявлено 10 Б, усередині 1 МБ
    raw = pack({"x": b"0" * 1000000})
    size, small = struct.pack("<I", 1000000), struct.pack("<I", 10)
    assert raw.count(size) == 2
    t.write("/tmp/bomb.zip", raw.replace(size, small))
    t.has(sh.run("unzip -d /tmp/z /tmp/bomb.zip; ls /tmp/z"), "CRC mismatch")
    t.hasnt(sh.run("ls /tmp/z"), r"(?m)^x$")
    sh.run("rm -r /tmp/z /tmp/y; rm /tmp/a.zip /tmp/b.zip /tmp/bad.zip /tmp/bomb.zip")
