# Вбудовані файли ОС: вміст rom/ -> src/system/romfs_data.h (не в git) -> /rom у прошивці (лише читання).
# Там системні Lua-команди (rom/bin, у кінці PATH) і бібліотеки (rom/lua, у package.path). Файл з тим самим
# іменем на /flash чи /sd (раніше в PATH) перекриває вбудований. У симуляторі /rom — сама папка rom/ (без заголовка).
# Заголовок переписується лише при зміні вмісту — інакше перекомпілювався б romfs.cpp на кожній збірці.
import os
import shutil

try:
    Import("env")  # noqa: F821 (SCons)
    root = env.subst("$PROJECT_DIR")  # noqa: F821
except NameError:  # запуск руками: python tools/romfs.py
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

src = os.path.join(root, "rom")
header = os.path.join(root, "src", "system", "romfs_data.h")

# Документація для man (rom/share/doc — не в git): docs/*.md без службових (протокол модуля, подяки)
doc_out = os.path.join(src, "share", "doc")
shutil.rmtree(os.path.join(doc_out, "lua"), ignore_errors=True)  # файли могли перейменувати
os.makedirs(os.path.join(doc_out, "lua"), exist_ok=True)
DOCS = ["shell.md", "hardware.md"] + sorted("lua/" + n for n in os.listdir(os.path.join(root, "docs", "lua")) if n.endswith(".md"))
for name in DOCS:
    with open(os.path.join(root, "docs", name), "rb") as f:
        data = f.read().replace(b"\r\n", b"\n")
    dst = os.path.join(doc_out, name)
    old_doc = None
    if os.path.exists(dst):
        with open(dst, "rb") as f:
            old_doc = f.read()
    if old_doc != data:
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

out = ["// Згенеровано tools/romfs.py з rom/ — не редагувати, не комітити", "#pragma once", ""]
for i, (rel, data) in enumerate(files):
    out.append("// %s" % rel)
    out.append("static const uint8_t ROM_%d[] = {" % i)
    for k in range(0, len(data), 24):
        out.append("    " + ",".join(str(b) for b in data[k:k + 24]) + ",")
    out.append("    0};")  # нуль у кінці — щоб масив не був порожнім
out.append("")
out.append("static const RomFile ROM_FILES[] = {")
for i, (rel, data) in enumerate(files):
    out.append('    {"%s", ROM_%d, %d},' % (rel, i, len(data)))
out.append("};")
text = "\n".join(out) + "\n"

old = None
if os.path.exists(header):
    with open(header, encoding="utf-8") as f:
        old = f.read()
if old != text:
    with open(header, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print("romfs: %d files, %d bytes" % (len(files), sum(len(d) for _, d in files)))
