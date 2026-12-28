"""Переглядач картинок (JPEG, PNG, BMP; без PSRAM — смугами), мікрофон, датчик руху."""
import io
import struct
import time
import wave

from PIL import Image

BOARDS = ("knob", "cardputer")


def run(t):
    lite = t.board == "cardputer"
    # Чотири кольорові чверті: видно і зсув, і дзеркало, і зайву смугу
    im = Image.new("RGB", (640, 360))
    quads = [(220, 30, 30), (30, 200, 30), (40, 60, 230), (230, 220, 40)]
    for i, c in enumerate(quads):
        im.paste(c, (i % 2 * 320, i // 2 * 180, i % 2 * 320 + 320, i // 2 * 180 + 180))
    for name, kind, args in (("a.jpg", "JPEG", {"quality": 92}), ("b.png", "PNG", {}), ("c.bmp", "BMP", {})):
        b = io.BytesIO()
        im.save(b, kind, **args)
        t.write(f"/sd/home/nilka/{name}", b.getvalue())
        t.lua(f'ui.open("files", "/sd/home/nilka/{name}")')
        time.sleep(2.5)
        t.shot(name[0])
        shot = Image.open(t.path("/sd").parent.parent / f"{name[0]}.bmp").convert("RGB")
        w, h = shot.size
        for i, c in enumerate(quads):
            got = shot.getpixel((w // 2 + (w // 8 if i % 2 else -w // 8), h // 2 + (h // 10 if i // 2 else -h // 10)))
            t.check(max(abs(a - b) for a, b in zip(got, c)) < 24, f"{name}: чверть {i}: {got} замість {c}")
        t.back()
    t.write("/sd/home/nilka/bad.jpg", b"\xff\xd8\xff\xe0" + b"x" * 400)
    t.lua('ui.open("files", "/sd/home/nilka/bad.jpg")')
    time.sleep(1)
    t.check(t.alive(), "зіпсований JPEG не валить")
    t.back()
    t.equal(list(t.path("/sd/tmp").glob(".image*")) if t.path("/sd/tmp").exists() else [], [], "тимчасового файлу немає")

    out = t.lua("""print(mic.available, imu.available)
local r = assert(mic.record("/tmp/m.wav", {max = 2}))
local top = -96
while r:state() == "recording" do local rms = r:level(50) top = math.max(top, rms) sys.sleep(100) end
print(r:state(), top > -60)
local m = assert(mic.open()) sys.sleep(500) print(#m:spectrum(16)) m:close()""")
    t.check(f"true\t{'true' if lite else 'false'}" in out, f"є мікрофон, датчик руху: {out}")
    t.check("done\ttrue" in out and "16" in out.split(), f"запис і спектр: {out}")
    with wave.open(str(t.path("/tmp/m.wav"))) as f:
        t.check(f.getframerate() == 16000 and abs(f.getnframes() - 32000) < 3000, f"WAV: {f.getnframes()}")
    out = t.lua("""local m, err = imu.open() print(m and "open" or err)
if m then print(select("#", m:read())) local x, y = m:tilt() print(math.abs(x) < 30, m:steps()) m:close() print(pcall(m.read, m)) end""")
    if lite:
        t.check(all(s in out for s in ("open", "6", "true\t0", "motion sensor is closed")), f"датчик: {out}")
    else:
        t.check("no motion sensor on this device" in out, f"без датчика: {out}")
