# Вбудовані файли ОС: вміст rom/ -> src/system/romfs_data.h, для NILKA_LITE — romfs_data_lite.h (не в git) -> /rom у прошивці (лише читання).
# Там системні Lua-команди (rom/bin, у кінці PATH) і бібліотеки (rom/lua, у package.path). Файл з тим самим
# іменем на /flash чи /sd (раніше в PATH) перекриває вбудований. У симуляторі /rom — сама папка rom/ (без заголовка).
# Заголовок переписується лише при зміні вмісту — інакше перекомпілювався б romfs.cpp на кожній збірці.
# Файл, якому стиснення допомагає, лежить у прошивці як gzip (packed > 0): прошивка розпаковує його при відкритті.
# Збірка без вмісту /rom (змінна оточення NILKA_NO_ROM=1 або -DNILKA_NO_ROM у build_flags): заголовок порожній, а rom/
# копіюється в data/.rom — /rom тоді читається з /flash/.rom (pio run -t uploadfs), правки Lua без перепрошивки.
#
# NILKA_LITE: крім тексту, .lua лежать ще й байткодом (nilka_luac із симулятора: sim/run.ps1): код виконується просто з flash,
# без компіляції на пристрої й без копії в RAM. Немає nilka_luac — скрипти компілює пристрій, як раніше (пам'яті йде більше).
import gzip
import os
import shutil
import struct
import subprocess
import tempfile

flags = ""
try:
    Import("env")  # noqa: F821 (SCons)
    root = env.subst("$PROJECT_DIR")  # noqa: F821
    flags = env.subst("$BUILD_FLAGS")  # noqa: F821
except NameError:  # запуск руками: python tools/romfs.py
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
no_rom = os.environ.get("NILKA_NO_ROM", "") not in ("", "0") or "NILKA_NO_ROM" in flags
lite = "NILKA_LITE" in flags  # без PSRAM: файли лежать як є — читаються просто з flash, без копії в RAM; стиснено лише тексти
# скриптів, що мають байткод: самі тексти потрібні хіба для cat, крім заголовка — він лишається відкритим

src = os.path.join(root, "rom")
# Свій заголовок на кожен вид: IDE переіндексовує проєкт (для knob) і посеред збірки — спільний ставав би чужим
header = os.path.join(root, "src", "system", "romfs_data_lite.h" if lite else "romfs_data.h")


def flash_code(d):
    """Байткод lua_dump -> те, що читає lundump.c з tools/opt_flags.py: код і номери рядків вирівняно на 4, імен змінних немає."""
    out = bytearray()
    pos = 0

    def take(n):
        nonlocal pos
        assert pos + n <= len(d)
        pos += n
        return d[pos - n:pos]

    def num():
        nonlocal pos
        x = 0
        while True:
            b = d[pos]
            pos += 1
            x = x << 7 | b & 127
            if b & 128:
                return x

    def put(x):
        b = [x & 127 | 128]
        while x > 127:
            x >>= 7
            b.append(x & 127)
        out.extend(reversed(b))

    def same():
        x = num()
        put(x)
        return x

    def string(keep=True):
        n = num()
        s = take(n - 1) if n else b""
        if keep:
            put(n)
            out.extend(s)

    def align():
        out.extend(b"\0" * (-len(out) % 4))

    def function():
        string()
        same()
        same()
        out.extend(take(3))
        n = same()
        align()
        out.extend(take(4 * n))
        for _ in range(same()):
            t = take(1)
            out.extend(t)
            if t[0] in (0x13, 0x03):
                out.extend(take(4))
            elif t[0] in (0x04, 0x14):
                string()
            else:
                assert t[0] in (0x00, 0x01, 0x11), t
        out.extend(take(3 * same()))
        for _ in range(same()):
            function()
        out.extend(take(same()))
        n = same()
        align()
        for _ in range(2 * n):
            out.extend(struct.pack("<i", num()))
        put(0)
        for _ in range(num()):
            string(False)
            num()
            num()
        put(0)
        for _ in range(num()):
            string(False)

    assert d[:4] == b"\x1bLua" and d[12:15] == b"\4\4\4", "nilka_luac: other number sizes"
    out.extend(take(24))
    function()
    assert pos == len(d)
    return bytes(out)


def head_size(data):
    """Заголовок скрипта (коментарі з @name...) і перший рядок коду — на ньому readManifest спиняється."""
    n = 0
    for line in data.splitlines(True):
        n += len(line)
        if line.strip() and not line.strip().startswith(b"--"):
            break
    return n


def compile_all(files):
    exe = next((p for p in (os.path.join(root, "build", "sim", c, "nilka_luac" + e) for c in ("Release", "") for e in (".exe", ""))
                if os.path.exists(p)), None)
    if not exe:
        print("romfs: no build/sim/Release/nilka_luac (powershell -File sim/run.ps1 cardputer -NoRun) - scripts are compiled on the device")
        return {}
    scripts = [rel for rel, _ in files if rel.endswith(".lua") and "/lang/" not in rel]
    with tempfile.TemporaryDirectory() as tmp:
        lst = os.path.join(tmp, "list")
        with open(lst, "w", encoding="utf-8", newline="\n") as f:
            for i, rel in enumerate(scripts):
                f.write("%s\t%s\t/rom%s\n" % (src + rel, os.path.join(tmp, "%d" % i), rel))
        subprocess.run([exe, lst], check=True)
        code = {}
        for i, rel in enumerate(scripts):
            with open(os.path.join(tmp, "%d" % i), "rb") as f:
                code[rel] = flash_code(f.read())
        return code


files = []
for d, dirs, names in os.walk(src):
    dirs.sort()
    for n in sorted(names):
        p = os.path.join(d, n)
        rel = "/" + os.path.relpath(p, src).replace("\\", "/")
        with open(p, "rb") as f:
            files.append((rel, f.read()))
files.sort()

# Копія для збірки без вмісту /rom; у звичайній — прибрати (інакше uploadfs возив би її марно)
rom_copy = os.path.join(root, "data", ".rom")
shutil.rmtree(rom_copy, ignore_errors=True)
if no_rom:
    for rel, data in files:
        dst = os.path.join(rom_copy, rel.lstrip("/"))
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        with open(dst, "wb") as f:
            f.write(data)
    print("romfs: NILKA_NO_ROM - %d files -> data/.rom (upload with -t uploadfs)" % len(files))
    files = []

out = ["// Згенеровано tools/romfs.py з rom/ — не редагувати, не комітити", "#pragma once", ""]
codes = compile_all(files) if lite and files else {}
entries = []
total = stored = 0
for i, (rel, data) in enumerate(files):
    code = codes.get(rel)
    body, plen, head = data, 0, 0
    if not lite or code:
        if code:
            head = head_size(data)
        packed = gzip.compress(data[head:], 9, mtime=0)
        if len(packed) + 64 < len(data) - head:  # дрібне — як є
            body, plen = data[:head] + packed, len(packed)
        else:
            head = 0
    total += len(data)
    stored += len(body)
    out.append("// %s" % rel)
    out.append("static const uint8_t ROM_%d[] = {" % i)
    for k in range(0, len(body), 24):
        out.append("    " + ",".join(str(b) for b in body[k:k + 24]) + ",")
    out.append("    0};")  # нуль у кінці — щоб масив не був порожнім
    if code:
        stored += len(code)
        out.append("alignas(4) static const uint8_t ROMC_%d[] = {" % i)
        for k in range(0, len(code), 24):
            out.append("    " + ",".join(str(b) for b in code[k:k + 24]) + ",")
        out.append("};")
    entries.append('    {"%s", ROM_%d, %d, %d, %s, %d, %d},' % (rel, i, len(data), plen, "ROMC_%d" % i if code else "nullptr", len(code or b""), head))
out.append("")
out.append("static const RomFile ROM_FILES[] = {")
out += entries or ["    {nullptr, nullptr, 0, 0, nullptr, 0, 0},  // порожній /rom (NILKA_NO_ROM)"]
out.append("};")
out.append("static const size_t ROM_COUNT = %d;" % len(entries))
text = "\n".join(out) + "\n"

old = None
if os.path.exists(header):
    with open(header, encoding="utf-8") as f:
        old = f.read()
if old != text:
    with open(header, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print("romfs: %d files, %d bytes (%d in firmware)" % (len(files), total, stored))
