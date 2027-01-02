"""Справжні пакети (../nilka_pkgs): ставляться, відкриваються без дозволів і з ними, видаляються начисто."""
import io
import pathlib
import re
import time
import zipfile

REPO = pathlib.Path(__file__).resolve().parents[4] / "nilka_pkgs"
BOARDS = ("knob", "lilka")
VARIANTS = tuple(sorted(p.name for p in (REPO / "packages").iterdir())) if REPO.exists() else ()


def newest(name):
    found = [p for p in (REPO / "pkgs").glob("*.zip") if re.match(re.escape(name) + r"-[\d.]+\.zip$", p.name)]
    if found:
        return max(found, key=lambda p: [int(x) for x in re.findall(r"\d+", p.stem[len(name):])]).read_bytes()
    buf, root = io.BytesIO(), REPO / "packages" / name  # ще не зібраний (tools/build.py) — просто з теки
    with zipfile.ZipFile(buf, "w", zipfile.ZIP_DEFLATED) as z:
        for p in sorted(root.rglob("*")):
            if p.is_file():
                z.write(p, p.relative_to(root).as_posix())
    return buf.getvalue()


def install(t, name):
    text = (REPO / "packages" / name / "install.lua").read_text(encoding="utf-8")
    m = re.search(r"\bdepends\s*=\s*{(.*?)}", text)
    for dep in re.findall(r'"([\w-]+)', m[1] if m else ""):
        install(t, dep)
    t.write(f"/sd/{name}.zip", newest(name))
    out = t.sh.sudo(f"pkg install -f /sd/{name}.zip", 40)
    t.has(t.sh.run("pkg list"), rf"(?m)^{re.escape(name)}\b", out)
    return text


def files(t, name):
    """Файли в /usr з ім'ям пакета; сторінка довідки команди з таким самим ім'ям буває і в пакета man."""
    return {str(p.relative_to(t.work)) for p in t.path("/sd/usr").rglob("*") if p.is_file() and re.search(rf"\b{re.escape(name)}\b", str(p.relative_to(t.work)))}


def run(t, name):
    t.lua("screensaver.wake(600) ext.set_enabled(true) if not ext.status().paired then ext.pair() end")
    before = files(t, name)
    text = install(t, name)
    m = re.search(r'\bmain\s*=\s*"([^"]+)"', text)
    if m:
        app = f"/usr/apps/{name}/{m[1]}"
        kinds = [k for k in re.findall(r"@permission\s+(\S+)", "\n".join(
            p.read_text(encoding="utf-8", errors="replace") for p in (REPO / "packages" / name).rglob("*.lua")))]
        for answer in ("deny", "allow"):
            for k in sorted(set(kinds)):
                if answer == "allow" and k == "net":  # тест не ходить в інтернет
                    continue
                t.sh.run(f"perm {answer} {name} {k}")
            t.lua(f'ui.launch("{app}")')
            time.sleep(3)
            t.shot(answer)
            t.check(t.alive(), f"{answer}: працює")
            for _ in range(3):
                t.back()
    elif name.startswith("theme"):
        t.lua(f'ui.set_theme("{name[6:]}")')
        time.sleep(2)
        t.shot("theme")
        t.see("Apps|Settings")
        t.lua('ui.set_theme("dark")')
    out = t.sh.sudo(f"pkg purge -f {name}", 20)
    t.hasnt(t.sh.run("pkg list"), rf"(?m)^{re.escape(name)}\b", out)
    left = sorted(files(t, name) - before)
    t.equal(left, [], "purge лишив файли")
    t.has(t.sh.run("echo ok"), "ok")
