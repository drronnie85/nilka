#!/usr/bin/env python3
"""Пакет `man` (довідка командного рядка) з docs/ -> ../nilka_pkgs/packages/man: python tools/manpkg.py

docs/man/<мова>/КОМАНДА.md -> man/<мова>/       розділ 1: команди ОС
docs/lua/*.md              -> man/uk/lua/       розділ 3 (без навчального first-app.md)
docs/shell, hardware.md    -> man/<мова>/guide/ розділ 7: теми
Щось змінилось — номер версії пакета зростає; далі `python tools/build.py` у nilka_pkgs.
Читає сторінки rom/bin/man.lua.
"""
import pathlib
import re
import shutil
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
DOCS = ROOT / "docs"
OUT = ROOT.parent / "nilka_pkgs" / "packages" / "man"


def pages():
    out = {}

    def add(src, dst):
        for p in sorted(src.glob("*.md")):
            out[f"{dst}/{p.name}"] = p.read_bytes().replace(b"\r\n", b"\n")

    for lang in sorted(p.name for p in (DOCS / "man").iterdir() if p.is_dir()):
        add(DOCS / "man" / lang, lang)
        add(DOCS / "shell" if lang == "uk" else DOCS / lang / "shell", f"{lang}/guide")
    add(DOCS / "lua", "uk/lua")
    del out["uk/lua/first-app.md"]
    out["uk/guide/hardware.md"] = (DOCS / "hardware.md").read_bytes().replace(b"\r\n", b"\n")
    return out


def main():
    spec = OUT / "install.lua"
    if not spec.exists():
        sys.exit(f"{spec} not found")
    new = pages()
    man = OUT / "man"
    old = {p.relative_to(man).as_posix(): p.read_bytes().replace(b"\r\n", b"\n") for p in man.rglob("*.md")}
    if new == old:
        print(f"man: {len(new)} pages, no changes")
        return
    shutil.rmtree(man, ignore_errors=True)
    for name, data in new.items():
        (man / name).parent.mkdir(parents=True, exist_ok=True)
        (man / name).write_bytes(data)
    text = spec.read_text(encoding="utf-8")
    if old:
        text = re.sub(r'(version = "\d+\.)(\d+)"', lambda m: f'{m[1]}{int(m[2]) + 1}"', text, count=1)
        spec.write_text(text, encoding="utf-8", newline="\n")
    print(f"man {re.search(r'version = .([0-9.]+)', text)[1]}: {len(new)} pages")


if __name__ == "__main__":
    main()
