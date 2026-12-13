#!/usr/bin/env python3
"""Зібрати пакет nilka (zip) з папки: python tools/mkpkg.py packages/hello [-o out_dir]

У папці мають бути install.lua (return { name=..., version=..., ... }) і зазвичай app/.
Результат — NAME-VERSION.zip (за замовчуванням у build/packages). Встановлення на пристрої:
  pkg install /sd/NAME-VERSION.zip     (або Налаштування -> Пакети -> Встановити з файлу)
"""
import argparse
import os
import re
import sys
import zipfile


def field(src, key):
    m = re.search(r'\b' + key + r'\s*=\s*["\']([^"\']+)["\']', src)
    return m.group(1) if m else None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dir")
    ap.add_argument("-o", "--out", default=os.path.join("build", "packages"))
    a = ap.parse_args()
    inst = os.path.join(a.dir, "install.lua")
    if not os.path.isfile(inst):
        sys.exit(f"{inst}: not found")
    src = open(inst, encoding="utf-8").read()
    name, version = field(src, "name"), field(src, "version")
    if not name or not version:
        sys.exit("install.lua: name/version not found")
    os.makedirs(a.out, exist_ok=True)
    out = os.path.join(a.out, f"{name}-{version}.zip")
    n = 0
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for root, dirs, files in os.walk(a.dir):
            dirs.sort()
            for f in sorted(files):
                if f.startswith(".") or f.endswith((".state", ".config")):
                    continue
                p = os.path.join(root, f)
                arc = os.path.relpath(p, a.dir).replace(os.sep, "/")
                z.write(p, arc)
                n += 1
    print(f"{out}: {n} files, {os.path.getsize(out)} bytes")


if __name__ == "__main__":
    main()
