# Заставка завантаження data/boot.gif (на пристрої — /flash/boot.gif): шматок періодичної таблиці, у якому займається
# плитка нікелю; вона вилітає вперед, решта гасне, а поруч проступає «lka» — [Ni]lka. Чорне тло — як екран заставки
# (src/system/splash.cpp). 240x240 — 1:1 і в колі Knob (вписаний квадрат 254), і на Лілці.
# Заразом — src/system/boot_lite.bin: середина тих самих кадрів, 240x135, для плат без PSRAM (Cardputer; лежить у прошивці).
#   python tools/gen_boot.py [кадри.png]     потрібен Pillow; шрифт — зі складу LVGL (після першої збірки)
import math
import os
import struct
import sys
import zlib

from PIL import Image, ImageDraw, ImageFilter, ImageFont

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
FONT = os.path.join(ROOT, ".pio/libdeps/knob/lvgl/scripts/built_in_font/Montserrat-Medium.ttf")
S, SS = 240, 3  # сторона кадру, згладжування
STEP = 60  # мс на кадр
LIGHT = (232, 245, 236)

# Стовпці 7..12 — навколо нікелю (рядок 1, стовпець 3)
TABLE = [
    [None, None, None, None, None, None, None],
    [("Mn", 25), ("Fe", 26), ("Co", 27), ("Ni", 28), ("Cu", 29), ("Zn", 30), ("Ga", 31)],
    [("Tc", 43), ("Ru", 44), ("Rh", 45), ("Pd", 46), ("Ag", 47), ("Cd", 48), ("In", 49)],
    [("Re", 75), ("Os", 76), ("Ir", 77), ("Pt", 78), ("Au", 79), ("Hg", 80), ("Tl", 81)],
    [("Bh", 107), ("Hs", 108), ("Mt", 109), ("Ds", 110), ("Rg", 111), ("Cn", 112), ("Nh", 113)],
]
fonts = {}


def font(px):
    px = max(int(px * SS), 1)
    if px not in fonts:
        fonts[px] = ImageFont.truetype(FONT, px)
    return fonts[px]


def ease(t):
    t = min(max(t, 0), 1)
    return t * t * (3 - 2 * t)


def out(t):
    return 1 - (1 - min(max(t, 0), 1)) ** 3


def mix(a, b, k):
    return tuple(int(u + (v - u) * k) for u, v in zip(a, b))


def tile(img, cx, cy, size, sym, num, lit, detail=0.0):
    """Плитка елемента; lit 0..1 — від ледь видної до зеленої, detail — маса й електрони (лише нікель)."""
    if cx + size < 0 or cy + size < 0 or cx - size > S or cy - size > S:
        return
    h = size / 2
    box = [int((cx - h) * SS), int((cy - h) * SS), int((cx + h) * SS), int((cy + h) * SS)]
    w, d = box[2] - box[0], ImageDraw.Draw(img)
    top, bottom = mix((3, 14, 9), (20, 122, 72), lit), mix((2, 8, 5), (4, 56, 33), lit)
    for y in range(box[1], box[3]):  # згори світліше
        d.line((box[0], y, box[2], y), fill=mix(top, bottom, (y - box[1]) / w))
    line = mix((12, 48, 30), LIGHT, lit)
    d.rectangle(box, outline=line, width=max(int(size * SS * (0.012 + 0.016 * lit)), 1))
    d.text((cx * SS, (cy + size * 0.19) * SS), sym, font=font(size * 0.56), fill=line, anchor="ms")
    d.text((box[2] - w * 0.09, box[1] + w * 0.09), str(num), font=font(size * 0.15), fill=line, anchor="rt")
    if detail > 0:
        c = mix(bottom, line, detail)
        d.text((box[0] + w * 0.09, box[1] + w * 0.09), "58.693", font=font(size * 0.115), fill=c, anchor="lt")
        d.text((cx * SS, box[3] - w * 0.09), "2-8-16-2", font=font(size * 0.115), fill=c, anchor="ms")


TILE = 100  # остаточна плитка
word = font(66)
wlen = word.getlength("lka") / SS
left = (S - TILE - 7 - wlen) / 2
END = (left + TILE / 2, S / 2)
BASE = S / 2 + TILE * 0.19  # «lka» — на одній лінії з «Ni»


def frame(t):
    img = Image.new("RGB", (S * SS, S * SS))
    # 0..1.0 — таблиця повільно наближається, зелене світло біжить до нікелю; 0.95..1.55 — виліт
    fly = ease((t - 0.95) / 0.6)
    cell = 50 + 8 * min(t, 1.6)
    fade = 1 - ease((t - 0.95) / 0.4)
    appear = ease(t / 0.3)
    if fade > 0:
        for r, row in enumerate(TABLE):
            for c, e in enumerate(row):
                if not e or e[0] == "Ni":
                    continue
                x, y = S / 2 + (c - 3) * cell, S / 2 + (r - 2) * cell + cell / 2
                wave = math.exp(-((t * 7.5 - 0.6 - (c + r * 0.6)) ** 2) / 0.9)
                tile(img, x, y, cell * 0.94, *e, lit=0.55 * wave)
        k = fade * appear
        if k < 1:
            img = Image.blend(Image.new("RGB", img.size), img, k)
    lit = ease((t - 0.35) / 0.45)
    x0, y0 = S / 2, S / 2 - cell / 2
    x, y = x0 + (END[0] - x0) * fly, y0 + (END[1] - y0) * fly
    size = cell * 0.94 + (TILE - cell * 0.94) * fly + 16 * math.sin(math.pi * fly)
    glow = max(0.0, lit * (1 - fly) * 0.5 + math.exp(-((t - 1.6) / 0.17) ** 2) * 0.9)
    if glow > 0.03:  # сяйво довкола плитки
        g = Image.new("L", (S, S))
        h = size / 2 + 5
        ImageDraw.Draw(g).rectangle((x - h, y - h, x + h, y + h), fill=int(150 * min(glow, 1)))
        g = g.filter(ImageFilter.GaussianBlur(9)).resize(img.size, Image.BILINEAR)
        img.paste((30, 150, 88), mask=g)
    tile(img, x, y, size, "Ni", 28, lit * appear if t < 0.35 else max(lit, 0.0), out((t - 1.45) / 0.35))
    if t < 0.3:
        img = Image.blend(Image.new("RGB", img.size), img, appear)
    for i, ch in enumerate("lka"):
        k = out((t - 1.5 - 0.13 * i) / 0.45)
        if k > 0:
            px = left + TILE + 7 + word.getlength("lka"[:i]) / SS - (1 - k) * 22
            m = Image.new("L", img.size)
            ImageDraw.Draw(m).text((px * SS, BASE * SS), ch, font=word, fill=int(255 * k), anchor="ls")
            m.paste(0, (0, 0, int((x + size / 2) * SS), m.size[1]))  # виїжджає з-за плитки
            img.paste(LIGHT, mask=m)
    return img.resize((S, S), Image.LANCZOS)


frames = [frame(i * STEP / 1000) for i in range(int(2.4 * 1000 / STEP) + 1)]
times = [STEP] * (len(frames) - 1) + [450]
strip = Image.new("RGB", (S, S * 8))
for i, k in enumerate((2, 6, 10, 14, 18, 22, 26, len(frames) - 1)):
    strip.paste(frames[k], (0, S * i))
pal = strip.quantize(128, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
colors = pal.getpalette()[:384]
colors[:3] = [0, 0, 0] if sum(colors[:3]) < 20 else colors[:3]
pal.putpalette(colors)
q = [f.quantize(palette=pal, dither=Image.Dither.NONE) for f in frames]
path = os.path.join(ROOT, "data", "boot.gif")
q[0].save(path, save_all=True, append_images=q[1:], duration=times, loop=0, optimize=False)
print(os.path.getsize(path), "bytes,", len(q), "frames,", sum(times) / 1000, "s")
# Без PSRAM: розмітка — у splash.cpp (Player). Останній кадр не повторюється, а триває довше
LW, LH = 240, 135
top = (S - LH) // 2
small = [f.crop((0, top, LW, top + LH)) for f in frames]
strip = Image.new("RGB", (LW, LH * 8))
for i, k in enumerate((2, 6, 10, 14, 18, 22, 26, len(frames) - 1)):
    strip.paste(small[k], (0, LH * i))
pal = strip.quantize(128, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE)
colors = pal.getpalette()[:384]
colors += [0] * (384 - len(colors))
colors[:3] = [0, 0, 0] if sum(colors[:3]) < 20 else colors[:3]
pal.putpalette(colors)
raw, ms = [], []
for f, t in zip(small, times):
    b = f.quantize(palette=pal, dither=Image.Dither.NONE).tobytes()
    if raw and raw[-1] == b:
        ms[-1] += t
    else:
        raw.append(b)
        ms.append(t)
z = zlib.compressobj(9, zlib.DEFLATED, -12)  # вікно 4 КБ
body = z.compress(b"".join(raw)) + z.flush()
rgb = [(r >> 3) << 11 | (g >> 2) << 5 | b >> 3 for r, g, b in zip(colors[::3], colors[1::3], colors[2::3])]
path = os.path.join(ROOT, "src", "system", "boot_lite.bin")
with open(path, "wb") as f:
    f.write(struct.pack("<4H", LW, LH, len(raw), 128) + struct.pack(">128H", *rgb) + struct.pack("<%dH" % len(ms), *ms) + body)
print(os.path.getsize(path), "bytes lite,", len(raw), "frames,", sum(ms) / 1000, "s")
if len(sys.argv) > 1:  # усі кадри одним малюнком
    sheet = Image.new("RGB", (S * 7, S * ((len(q) + 6) // 7)))
    for i, f in enumerate(q):
        sheet.paste(f.convert("RGB"), (i % 7 * S, i // 7 * S))
    sheet.save(sys.argv[1])
