"""Спрайти Lua: пікселі картинок, прозорість і поворот. Без PSRAM вони стиснуті: до 4 кольорів — палітрою, більше — шматками."""
import random
import struct
import time

BOARDS = ("knob", "cardputer")
CLEAR = (255, 0, 255)
BACK = (0, 0, 255)
# Лише крайні значення каналів: у RGB332 і RGB565 вони точні
COLORS = [(255, 255, 255), (255, 0, 0), (0, 255, 0), (255, 255, 0), (0, 255, 255), (0, 0, 0)]


def bmp(w, h, px):
    stride = (w * 3 + 3) & ~3
    rows = b"".join(b"".join(bytes(px[y * w + x][::-1]) for x in range(w)).ljust(stride, b"\0") for y in reversed(range(h)))
    return b"BM" + struct.pack("<IHHIIiiHHIIiiII", 54 + len(rows), 0, 0, 54, 40, w, h, 1, 24, 0, len(rows), 2835, 2835, 0, 0) + rows


def picture(w, h, colors, longest, rnd):
    """Відрізки випадкової довжини; усі кольори є."""
    px = []
    while len(px) < w * h:
        px += [rnd.choice(colors)] * rnd.randint(1, longest)
    px[:len(colors)] = colors
    return px[:w * h]


def read(path):
    data = path.read_bytes()
    w, h = (int.from_bytes(data[i:i + 4], "little", signed=True) for i in (18, 22))
    at, bpp = int.from_bytes(data[10:14], "little"), int.from_bytes(data[28:30], "little") // 8
    stride = (w * bpp + 3) & ~3

    def pixel(x, y):
        p = at + stride * (h - 1 - y if h > 0 else y) + x * bpp
        return data[p + 2], data[p + 1], data[p]
    return pixel


def run(t):
    rnd = random.Random(7)
    pics = {  # w, h, кольори, найдовший відрізок
        "two": (40, 40, COLORS[:1] + [CLEAR], 9),
        "four": (31, 31, COLORS[:3] + [CLEAR], 3),
        "five": (31, 31, COLORS[:4] + [CLEAR], 3),
        "many": (33, 33, COLORS + [CLEAR], 1),
        "wide": (100, 30, COLORS[:2], 90),  # відрізки понад 64
        "one": (70, 4, COLORS[1:2], 90),
    }
    made = {}
    for name, (w, h, colors, longest) in pics.items():
        made[name] = picture(w, h, colors, longest, rnd)
        t.write(f"/tmp/{name}.bmp", bmp(w, h, made[name]))
    knob = t.board == "knob"  # на круглому — ближче до середини
    place = {"two": (0, 0), "four": (45, 0), "five": (80, 0), "many": (115, 0), "wide": (0, 45), "one": (105, 45), "turned": (150, 0),
             "turned5": (115, 52)}
    dx, dy = (80, 130) if knob else (5, 30)
    lines = ["nilka.need_gui() nilka.fullscreen = true", "local M = display.color565(255, 0, 255)", "local i = {}"]
    lines += [f'i.{n} = resources.load_image("/tmp/{n}.bmp", M)' for n in pics]
    lines += ["i.turned = resources.rotate_image(i.two, 180, M)", "i.turned5 = resources.rotate_image(i.five, 180, M)", "while true do",
              "display.fill_screen(display.color565(0, 0, 255))"]
    lines += [f"display.draw_image(i.{n}, {dx + px}, {dy + py})" for n, (px, py) in place.items()]
    lines += ["for x = 0, 59 do display.draw_pixel(%d + x, %d, display.color565((x %% 8) * 36 + 3, (x // 8) * 36 + 3, 0)) end" % (dx, dy + 80)]
    lines += ["display.render() util.sleep(0.05)", "end"]
    t.write("/tmp/spr.lua", "\n".join(lines))
    t.lua('screensaver.wake(60) ui.launch("/tmp/spr.lua")')
    time.sleep(2)
    t.shot("sprites")
    pixel = read(t.work / "sprites.bmp")
    made["turned"], pics["turned"] = made["two"][::-1], pics["two"]
    made["turned5"], pics["turned5"] = made["five"][::-1], pics["five"]
    for n, (px, py) in place.items():
        w, h = pics[n][:2]
        bad = [(x, y) for y in range(h) for x in range(w)
               if any(abs(a - b) > 8 for a, b in zip(pixel(dx + px + x, dy + py + y), BACK if made[n][y * w + x] == CLEAR else made[n][y * w + x]))]
        t.check(not bad, f"{n}: {len(bad)} не тих пікселів, перші {bad[:3]}")
    row = [pixel(dx + x, dy + 80) for x in range(60)]
    t.equal(len(set(row)), 60, "60 кольорів в одному рядку")
    t.back()
    t.see("Apps|Settings")
