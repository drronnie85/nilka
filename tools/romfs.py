# Вбудовані файли ОС: вміст rom/ -> src/system/romfs_data.h (не в git) -> /rom у прошивці (лише читання).
# Там системні Lua-команди (rom/bin, у кінці PATH) і бібліотеки (rom/lua, у package.path). Файл з тим самим
# іменем на /flash чи /sd (раніше в PATH) перекриває вбудований. У симуляторі /rom — сама папка rom/ (без заголовка).
# Заголовок переписується лише при зміні вмісту — інакше перекомпілювався б romfs.cpp на кожній збірці.
# Файл, якому стиснення допомагає, лежить у прошивці як gzip (packed > 0): прошивка розпаковує його при відкритті.
# Збірка без вмісту /rom (змінна оточення NILKA_NO_ROM=1 або -DNILKA_NO_ROM у build_flags): заголовок порожній, а rom/
# копіюється в data/.rom — /rom тоді читається з /flash/.rom (pio run -t uploadfs), правки Lua без перепрошивки.
import gzip
import os
import shutil

flags = ""
try:
    Import("env")  # noqa: F821 (SCons)
    root = env.subst("$PROJECT_DIR")  # noqa: F821
    flags = env.subst("$BUILD_FLAGS")  # noqa: F821
except NameError:  # запуск руками: python tools/romfs.py
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
no_rom = os.environ.get("NILKA_NO_ROM", "") not in ("", "0") or "NILKA_NO_ROM" in flags

src = os.path.join(root, "rom")
header = os.path.join(root, "src", "system", "romfs_data.h")

# Документація для man (rom/share/doc — не в git): docs/shell, docs/lua і те, що корисно на самому пристрої
doc_out = os.path.join(src, "share", "doc")
shutil.rmtree(doc_out, ignore_errors=True)  # файли могли перейменувати
DOCS = ["hardware.md"]
for d in ("shell", "lua"):
    os.makedirs(os.path.join(doc_out, d), exist_ok=True)
    # first-app.md — навчальний, з картинками: на пристрої його не читають
    DOCS += sorted(d + "/" + n for n in os.listdir(os.path.join(root, "docs", d)) if n.endswith(".md") and n != "first-app.md")
    en = os.path.join(root, "docs", "en", d)  # переклади: rom/share/doc/en/... (man бере за мовою системи)
    if os.path.isdir(en):
        os.makedirs(os.path.join(doc_out, "en", d), exist_ok=True)
        DOCS += sorted("en/" + d + "/" + n for n in os.listdir(en) if n.endswith(".md"))
for name in DOCS:
    with open(os.path.join(root, "docs", name), "rb") as f:
        data = f.read().replace(b"\r\n", b"\n")
    dst = os.path.join(doc_out, name)
    with open(dst, "wb") as f:
        f.write(data)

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
entries = []
total = stored = 0
for i, (rel, data) in enumerate(files):
    packed = gzip.compress(data, 9, mtime=0)
    body, plen = (packed, len(packed)) if len(packed) + 64 < len(data) else (data, 0)  # дрібне — як є
    total += len(data)
    stored += len(body)
    out.append("// %s" % rel)
    out.append("static const uint8_t ROM_%d[] = {" % i)
    for k in range(0, len(body), 24):
        out.append("    " + ",".join(str(b) for b in body[k:k + 24]) + ",")
    out.append("    0};")  # нуль у кінці — щоб масив не був порожнім
    entries.append('    {"%s", ROM_%d, %d, %d},' % (rel, i, len(data), plen))
out.append("")
out.append("static const RomFile ROM_FILES[] = {")
out += entries or ["    {nullptr, nullptr, 0, 0},  // порожній /rom (NILKA_NO_ROM)"]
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
