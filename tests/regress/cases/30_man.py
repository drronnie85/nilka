"""Довідка man: окремий пакет, сторінка на кожну команду, сторінки інших пакетів, розділи Lua й тем."""
import pathlib
import re

ROOT = pathlib.Path(__file__).resolve().parents[3]
REPO = ROOT.parent / "nilka_pkgs"
VARIANTS = ("package", "own")


def run(t, part):
    {"package": package, "own": own}[part](t)


def package(t):
    sh = t.sh
    out = sh.run("man ls; echo code=$?")
    t.has(out, "pkg install man", "без пакета — підказка")
    t.has(out, "code=1")
    zips = list((REPO / "pkgs").glob("man-*.zip"))
    t.equal(len(zips), 1, "пакет man зібрано")
    t.write("/sd/man.zip", zips[0].read_bytes())
    t.has(sh.sudo("pkg install -f /sd/man.zip", 120), "Installing man")

    out = sh.run("man ls; echo code=$?")
    t.has(out, r"ls \[-lhSr\]")
    t.has(out, "code=0")
    t.hasnt(out, r"\]\(|```|^# ", "розмітки не видно")
    t.has(sh.run("man more"), r"less \[FILE", "сторінка-посилання")
    t.has(sh.run("man '['"), r"test EXPR")
    t.has(sh.run("man ."), r"source FILE")
    t.has(sh.run("man wifi"), r"man 3 wifi", "підказка про модуль Lua")
    t.has(sh.run("man 3 wifi"), r"wifi\.\w+")
    t.has(sh.run("man ui.ask"), r"ui\.ask")
    t.has(sh.run("man cron"), "crontab", "тема")
    t.has(sh.run("man 7 language | wc -l"), r"^\d{3}", "тема цілком")
    t.has(sh.run("man if"), "elif")
    t.has(sh.run("man -k crc"), r"(?m)^cksum - ")
    t.has(sh.run("man ../en/ls; man nosuchthing"), "No manual entry for nosuchthing")

    # Кожна команда має сторінку обома мовами, і зайвих сторінок немає
    out = sh.run("help", timeout=20)
    names = set(re.findall(r"(?m)^  (\S+)", out.split("Programs in")[0]))
    names |= set(re.search(r"Programs in /rom/bin[^\n]*\n((?:  [^\n]*\n?| [^\n]*\n?)+)", out)[1].split())
    names = {n for n in names if re.match(r"[a-z]", n)} - {"redirect:"}
    t.check(len(names) > 140, f"команд у help: {len(names)}")
    for lang in ("uk", "en"):
        have = {p.stem for p in (ROOT / "docs/man" / lang).glob("*.md")}
        t.equal(sorted(names - have), [], f"команди без сторінки ({lang})")
        t.equal(sorted(have - names), [], f"сторінки без команди ({lang})")

    # Пакет зібрано з теперішніх docs/man
    for p in (ROOT / "docs/man").rglob("*.md"):
        rel = p.relative_to(ROOT / "docs/man")
        packed = REPO / "packages/man/man" / rel
        t.check(packed.exists() and packed.read_text(encoding="utf-8") == p.read_text(encoding="utf-8"),
                f"{rel}: застаріла в пакеті — tools/manpkg.py")

    t.has(sh.sudo("pkg autoremove"), "nothing to remove", "man — не бібліотека")
    sh.sudo("pkg remove man", 120)
    t.check(not t.path("/sd/usr/share/man/en").exists(), "сторінки прибрано")
    t.has(sh.run("man ls"), "pkg install man")


def own(t):
    sh = t.sh
    page = "# hey\n\nSay hey to `NAME`\n\n```\nhey [-l] NAME\n```\n\n- `-l` — loud\n"
    files = {"/bin/hey.lua": 'print("hey")', "/man/en/hey.md": page, "/man/uk/heyuk.md": "# heyuk\n\nлише українською\n"}
    sh.sudo("pkg install -f " + t.package("hey", 'return { name="hey", version="1.0" }', files))
    out = sh.run("man hey")
    t.has(out, r"hey \[-l\] NAME", "сторінка пакета без пакета man")
    t.has(out, "• -l — loud")
    t.has(sh.run("man heyuk"), "лише українською", "немає мовою системи — інша")
    t.has(sh.run("man -k loud"), "hey - Say hey to NAME")
    lib = {"/lib/hl.lua": "return 1", "/man/en/hl.md": "# hl\n\nlib\n"}
    sh.sudo("pkg install -f " + t.package("hl", 'return { name="hl", version="1.0" }', lib))
    sh.sudo("pkg autoremove")
    t.has(sh.run("pkg list"), r"(?m)^hey\b")
    t.hasnt(sh.run("pkg list"), r"(?m)^hl\b", "бібліотека зі сторінкою man — усе ще бібліотека")
    sh.sudo("pkg remove hey")
    t.has(sh.run("man hey"), "No manual entry for hey")
