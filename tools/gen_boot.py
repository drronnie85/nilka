# Заставка завантаження data/boot.gif (на пристрої — /flash/boot.gif): слово «nilka», літери з'являються по черзі, крапка
# над «i» падає на місце й дихає, поки система стартує. Чорне тло — як екран заставки (src/system/splash.cpp).
#   python tools/gen_boot.py      потрібен Pillow; шрифт — зі складу LVGL (після першої збірки)
import math
import os

from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
FONT = os.path.join(ROOT, ".pio/libdeps/knob/lvgl/scripts/built_in_font/Montserrat-Medium.ttf")
W, H, SS = 240, 120, 4  # вужче за вписаний у круглий екран квадрат (254)
TEXT, DOT = (236, 240, 244), (33, 150, 243)
font = ImageFont.truetype(FONT, 78 * SS)
WORD = "n\u0131lka"  # i без крапки: крапка — окремо
width = font.getlength(WORD)
x0, base = (W * SS - width) / 2, 88 * SS
pos = [x0 + font.getlength(WORD[:i]) for i in range(len(WORD))]
ibox = font.getbbox("i", anchor="ls")
jbox = font.getbbox("\u0131", anchor="ls")
dot_x = pos[1] + (jbox[0] + jbox[2]) / 2
dot_r = 6.2 * SS
dot_y = base + ibox[1] + dot_r


def ease(t):
    t = min(max(t, 0), 1)
    return 1 - (1 - t) ** 3


def bounce(t):  # падіння з одним відскоком
    t = min(max(t, 0), 1)
    return (t / 0.6) ** 2 if t < 0.6 else 1 - 0.14 * (1 - ((t - 0.8) / 0.2) ** 2)


def frame(t, glow=0.0):  # t — секунди
    img = Image.new("RGB", (W * SS, H * SS))
    for i, ch in enumerate(WORD):
        k = ease((t - 0.11 * i) / 0.45)
        if k > 0:
            layer = Image.new("L", img.size)
            ImageDraw.Draw(layer).text((pos[i], base + (1 - k) * 18 * SS), ch, font=font, fill=int(255 * k), anchor="ls")
            img.paste(TEXT, mask=layer)
    k = (t - 0.75) / 0.6
    if k > 0:
        y = dot_y - (1 - bounce(k)) * 40 * SS
        r = dot_r * (1 + 0.22 * glow)
        c = tuple(int(v + (255 - v) * 0.45 * glow) for v in DOT)
        ImageDraw.Draw(img).ellipse((dot_x - r, y - r, dot_x + r, y + r), fill=c)
    return img.resize((W, H), Image.LANCZOS)


frames, times = [], []
for i in range(29):
    frames.append(frame(i * 0.05))
    times.append(50)
pulse = [0.5 - 0.5 * math.cos(2 * math.pi * i / 14) for i in range(14)]
still = [frame(9, g) for g in pulse]
for _ in range(6):  # ~8 с, потім усе спочатку
    frames += still
    times += [90] * len(still)
# Палітра — саме потрібні відтінки: сірі, синя крапка на чорному, її сяйво
mix = lambda c, d, k: tuple(int(u + (v - u) * k) for u, v in zip(c, d))
colors = [mix((0, 0, 0), TEXT, i / 19) for i in range(20)] + [mix((0, 0, 0), DOT, i / 12) for i in range(1, 13)]
colors += [mix(DOT, (255, 255, 255), 0.45 * g) for g in (0.14, 0.28, 0.42, 0.57, 0.71, 0.86, 1)]
pal = Image.new("P", (1, 1))
pal.putpalette([v for c in colors for v in c])
q = [f.quantize(palette=pal, dither=Image.Dither.NONE) for f in frames]
out = os.path.join(ROOT, "data", "boot.gif")
q[0].save(out, save_all=True, append_images=q[1:], duration=times, loop=0, optimize=False)
print(os.path.getsize(out), "bytes,", sum(times) / 1000, "s")
