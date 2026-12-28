"""Диктофон: записати, відкрити список (курсор — на найновішому), програти, повернутись — екран малюється."""
import pathlib
import time

from PIL import Image

BOARDS = ("cardputer",)
PKGS = pathlib.Path(__file__).resolve().parents[4] / "nilka_pkgs" / "pkgs"


def run(t):
    z = max(PKGS.glob("recorder-*.zip"), key=lambda p: [int(x) for x in p.stem.split("-")[1].split(".")])
    t.write("/tmp/recorder.zip", z.read_bytes())
    t.sh.sudo("pkg install /tmp/recorder.zip")
    for p in ("mic", "files"):
        t.sh.run(f"perm allow recorder {p}")

    def colors(name):
        t.shot(name)
        return len(set(Image.open(t.path("/sd").parent.parent / f"{name}.bmp").convert("RGB").crop((10, 40, 230, 130)).getdata()))

    t.lua('ui.launch("/usr/apps/recorder/recorder.lua")')
    time.sleep(1.5)
    t.check(colors("r1") > 3, "диктофон намальовано")
    for _ in range(2):  # два записи, щоб було з чого вибирати
        t.key("a")
        time.sleep(2.2)
        t.key("a")
        time.sleep(0.8)
    wavs = sorted(t.path("/home/nilka/recordings").glob("*.wav"))
    t.check(len(wavs) == 2 and all(p.stat().st_size > 20000 for p in wavs), f"записано: {[(p.name, p.stat().st_size) for p in wavs]}")
    t.key("right")
    t.see("Recordings|Записи")
    time.sleep(0.6)
    t.check("20" in t.selected(), f"курсор — на записі: {t.selected()!r}")
    t.key("a")
    t.see("Play|Відтворити")
    t.key("a")
    time.sleep(0.8)
    t.check(colors("r2") > 3, "програвання намальовано")
    t.back()
    time.sleep(0.5)
    t.check(colors("r3") > 3, "після повернення намальовано")
