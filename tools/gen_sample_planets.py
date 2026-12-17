# Приклади картинок для sdcard/media (процедурні, CC0): по планеті на формат.
#   python tools/gen_sample_planets.py [OUT_DIR]      потрібні numpy і Pillow
#   Blue planet.jpg — океани, хмари, супутник; Ice giant.png — кільця; Moon.bmp — кратери; Lava planet.gif — обертається
import os
import sys

import numpy as np
from PIL import Image

OUT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "sdcard", "media")


def smooth(a, b, v):
    t = np.clip((v - a) / (b - a), 0, 1)
    return t * t * (3 - 2 * t)


class Noise:  # гладкий шум у 3D: на кулі без швів
    def __init__(self, seed):
        self.p = np.random.default_rng(seed).random((32, 32, 32), dtype=np.float32)

    def at(self, x, y, z):
        out = 0
        i = [np.floor(v).astype(int) for v in (x, y, z)]
        f = [v - np.floor(v) for v in (x, y, z)]
        f = [t * t * (3 - 2 * t) for t in f]
        for a in (0, 1):
            for b in (0, 1):
                for c in (0, 1):
                    w = (f[0] if a else 1 - f[0]) * (f[1] if b else 1 - f[1]) * (f[2] if c else 1 - f[2])
                    out = out + w * self.p[(i[0] + a) % 32, (i[1] + b) % 32, (i[2] + c) % 32]
        return out

    def fbm(self, x, y, z, freq=2.0, octaves=5):
        s, a, t = 0, 0.5, 0
        for _ in range(octaves):
            s = s + a * self.at(x * freq + 7, y * freq + 11, z * freq + 5)
            t += a
            a *= 0.5
            freq *= 2.03
        return s / t


def grade(v, stops):  # [(позиція, (r, g, b))]
    xs = [s[0] for s in stops]
    return np.stack([np.interp(v, xs, [s[1][k] for s in stops]) for k in range(3)], -1)


class Ball:
    def __init__(self, n, cx, cy, r, light=(-0.6, -0.45, 0.66)):
        y, x = np.mgrid[0:n, 0:n].astype(np.float32)
        self.x, self.y = (x - cx) / r, (y - cy) / r
        self.d = np.hypot(self.x, self.y)
        self.z = np.sqrt(np.maximum(1 - self.d**2, 0))
        self.mask = np.clip((1 - self.d) * r + 0.5, 0, 1)
        self.l = np.array(light) / np.linalg.norm(light)
        self.shade = np.clip(self.x * self.l[0] + self.y * self.l[1] + self.z * self.l[2], 0, 1)

    def turned(self, spin, tilt):  # координати на поверхні після повороту
        c, s = np.cos(tilt), np.sin(tilt)
        y, z = self.y * c - self.z * s, self.y * s + self.z * c
        c, s = np.cos(spin), np.sin(spin)
        return self.x * c + z * s, y, -self.x * s + z * c

    def rim(self, width):  # сяйво атмосфери зі світлого боку
        side = np.clip(0.3 + self.x * self.l[0] + self.y * self.l[1], 0, 1)
        return np.exp(-np.maximum(self.d - 1, 0) / width) * (self.d >= 0.995) * side


def sky(n, seed, tint):
    rng = np.random.default_rng(seed)
    y, x = np.mgrid[0:n, 0:n] / n
    img = np.zeros((n, n, 3), np.float32)
    for _ in range(3):
        px, py, w = rng.random(), rng.random(), rng.uniform(0.2, 0.4)
        img += np.array(tint) * np.exp(-((x - px) ** 2 + (y - py) ** 2) / w**2)[..., None]
    for _ in range(int(n * n / 900)):
        a, b = rng.integers(1, n - 1, 2)
        v, h = rng.random() ** 2.5, rng.uniform(-0.15, 0.15)
        img[a, b] += np.array([1 + h, 1, 1 - h]) * (0.25 + v)
        if v > 0.6:
            for da, db in ((1, 0), (-1, 0), (0, 1), (0, -1)):
                img[a + da, b + db] += v * 0.3
    return img


def put(img, color, mask):
    return img * (1 - mask[..., None]) + color * mask[..., None]


def final(img, n):  # згладжування: рахуємо удвічі більшим
    img = np.clip(img, 0, 1) ** (1 / 1.2)
    return Image.fromarray((img * 255 + 0.5).astype(np.uint8)).resize((n, n), Image.LANCZOS)


def blue_planet(n=360, ss=2):
    m = n * ss
    b = Ball(m, m * 0.5, m * 0.52, m * 0.35)
    q = b.turned(0.9, 0.35)
    ns = Noise(3)
    land = ns.fbm(*q, freq=1.5, octaves=7)
    height = smooth(0.5, 0.68, land)
    sea = grade(smooth(0.3, 0.5, land), [(0, (0.01, 0.06, 0.2)), (0.7, (0.02, 0.17, 0.38)), (1, (0.08, 0.42, 0.5))])
    soil = grade(height, [(0, (0.22, 0.38, 0.14)), (0.35, (0.36, 0.42, 0.18)), (0.7, (0.52, 0.42, 0.26)), (1, (0.75, 0.7, 0.62))])
    isl = smooth(0.497, 0.503, land)
    col = put(sea, soil, isl)
    ice = smooth(0.8, 0.88, np.abs(q[1]) + (land - 0.5) * 0.5)
    col = put(col, np.array([0.93, 0.96, 1.0]), ice)
    half = np.array([0, 0, 1.0]) + b.l
    half /= np.linalg.norm(half)
    gloss = np.clip(b.x * half[0] + b.y * half[1] + b.z * half[2], 0, 1) ** 60 * (1 - isl) * (1 - ice) * 0.6
    w = Noise(9)
    warp = w.fbm(*q, freq=2, octaves=3)
    cloud = smooth(0.53, 0.72, w.fbm(q[0] + warp, q[1] * 1.8, q[2] + warp, freq=2.4, octaves=6)) * 0.9
    col = put(col, np.array([1.0, 1.0, 1.0]), cloud)
    lit = col * (0.02 + 1.1 * b.shade)[..., None] + gloss[..., None] * (1 - cloud)[..., None]
    lit += np.array([0.25, 0.5, 1.0]) * ((1 - b.z) ** 3 * b.shade ** 0.5 * 0.7)[..., None]
    img = put(sky(m, 1, (0.02, 0.04, 0.1)), lit, b.mask)
    img += np.array([0.2, 0.45, 1.0]) * (b.rim(0.035) * 0.8)[..., None]
    moon = Ball(m, m * 0.83, m * 0.2, m * 0.055)
    t = moon.turned(0, 0)
    gray = (0.45 + 0.5 * Noise(5).fbm(*t, freq=3))[..., None] * np.array([1.0, 0.98, 0.94])
    return final(put(img, gray * (0.02 + moon.shade)[..., None], moon.mask), n)


def ice_giant(n=360, ss=2):
    m = n * ss
    b = Ball(m, m * 0.5, m * 0.5, m * 0.29, (0.62, -0.4, 0.67))
    tilt = np.deg2rad(64)
    c, s = np.cos(tilt), np.sin(tilt)
    u, v = b.x * c + b.y * s, -b.x * s + b.y * c  # вісь лежить на боці, як в Урана
    ns = Noise(21)
    wob = ns.fbm(*b.turned(0, 0), freq=1.2, octaves=4) - 0.5
    col = grade(0.5 + 0.5 * np.sin(v * 5 + wob * 2.2), [(0, (0.35, 0.72, 0.8)), (0.5, (0.5, 0.85, 0.88)), (1, (0.72, 0.94, 0.95))])
    cap = np.exp(-(((v + 0.72) / 0.3) ** 2 + (u / 0.6) ** 2))
    col = put(col, np.array([0.92, 1.0, 1.0]), cap * 0.6)
    spot = np.exp(-(((v - 0.3) / 0.07) ** 2 + ((u + 0.25) / 0.16) ** 2))
    col = put(col, np.array([0.1, 0.35, 0.55]), spot * 0.8)
    lit = col * (0.02 + 1.05 * b.shade)[..., None]
    k = 0.28  # наскільки розкрите кільце
    r = np.hypot(u, v / k)
    ring = sum(a * np.exp(-(((r - p) / w) ** 2)) for p, w, a in ((1.36, 0.012, 0.5), (1.45, 0.02, 0.75), (1.56, 0.012, 0.5), (1.68, 0.035, 0.9)))
    tex = 0.8 + 0.2 * np.sin(r * 160)
    shadow = 1 - 0.85 * ((b.x * b.l[0] + b.y * b.l[1]) < 0) * smooth(1.02, 0.96, np.abs(b.x * b.l[1] - b.y * b.l[0]) / np.hypot(b.l[0], b.l[1]))
    rc = np.array([0.78, 0.88, 0.95]) * (tex * shadow)[..., None]
    img = sky(m, 4, (0.04, 0.02, 0.09))
    img = put(img, rc, np.clip(ring, 0, 1))
    img = put(img, lit, b.mask)
    img += np.array([0.3, 0.75, 0.85]) * (b.rim(0.03) * 0.5)[..., None]
    front = np.clip(ring, 0, 1) * (v > 0)
    return final(put(img, rc, front), n)


def cratered_moon(n=360, ss=2):
    m = n * ss
    b = Ball(m, m * 0.5, m * 0.5, m * 0.44, (-0.75, -0.3, 0.45))
    q = np.stack(b.turned(0.3, 0.2), -1)
    rng = np.random.default_rng(12)
    h = np.zeros((m, m), np.float32)
    bright = np.zeros((m, m), np.float32)
    for k in range(420):
        c = rng.normal(size=3)
        c /= np.linalg.norm(c)
        if c @ np.array([-np.sin(0.3), 0.2, np.cos(0.3)]) < -0.3:
            continue
        rad = 0.018 + 0.16 * rng.random() ** 7
        d = np.linalg.norm(q - c, axis=-1) / rad
        h += rad * np.where(d < 1, 0.55 * (d * d - 1), 0) + rad * 0.28 * np.exp(-(((d - 1) / 0.22) ** 2))
        if k % 37 == 0:
            bright += 0.35 * np.exp(-((d / 3.2) ** 2))
    ns = Noise(8)
    rough = ns.fbm(*np.moveaxis(q, -1, 0), freq=5, octaves=6)
    mare = smooth(0.52, 0.62, ns.fbm(*np.moveaxis(q, -1, 0), freq=1.1, octaves=4))
    h += rough * 0.03
    gy, gx = np.gradient(h, 1 / (m * 0.44))
    nx, ny, nz = b.x - gx * 1.2, b.y - gy * 1.2, np.maximum(b.z, 0.05)
    ln = np.sqrt(nx**2 + ny**2 + nz**2)
    shade = np.clip((nx * b.l[0] + ny * b.l[1] + nz * b.l[2]) / ln, 0, 1) * smooth(-0.02, 0.12, b.shade)
    alb = (0.62 + 0.25 * (rough - 0.5) - 0.22 * mare + bright)[..., None] * np.array([1.0, 0.97, 0.92])
    return final(put(sky(m, 6, (0.02, 0.02, 0.03)), alb * (0.015 + 1.25 * shade)[..., None], b.mask), n)


def lava_planet(n=240, frames=48, ss=2):
    m = n * ss
    b = Ball(m, m * 0.5, m * 0.5, m * 0.42, (-0.55, -0.45, 0.7))
    ns = Noise(33)
    back = sky(m, 7, (0.07, 0.015, 0.02))
    out = []
    for f in range(frames):
        q = b.turned(2 * np.pi * f / frames, 0.3)
        warp = ns.fbm(*q, freq=1.7, octaves=3)
        crack = np.abs(ns.fbm(q[0] + warp * 0.6, q[1] + warp * 0.6, q[2], freq=2.3, octaves=5) - 0.5)
        hot = smooth(0.055, 0.0, crack)
        rock = grade(ns.fbm(*q, freq=4, octaves=4), [(0.3, (0.07, 0.05, 0.06)), (0.6, (0.24, 0.15, 0.13)), (0.8, (0.4, 0.26, 0.2))])
        glow = grade(hot, [(0, (0, 0, 0)), (0.3, (0.5, 0.05, 0.01)), (0.7, (1.0, 0.4, 0.04)), (1, (1.0, 0.9, 0.45))])
        col = rock * (0.05 + 1.1 * b.shade)[..., None] + glow
        img = put(back, col, b.mask) + np.array([1.0, 0.3, 0.08]) * (b.rim(0.04) * 0.5)[..., None]
        out.append(final(img, n))
    # одна палітра на всі кадри і без розсіювання — фон не мерехтить, файл малий
    sheet = Image.new("RGB", (n * 4, n))
    for i in range(4):
        sheet.paste(out[i * frames // 4], (n * i, 0))
    pal = sheet.quantize(128, method=Image.Quantize.MEDIANCUT)
    return [o.quantize(palette=pal, dither=Image.Dither.NONE) for o in out]


if __name__ == "__main__":
    path = lambda name: os.path.join(OUT, "Nilka - " + name)
    blue_planet().save(path("Blue planet.jpg"), quality=90)
    ice_giant().save(path("Ice giant.png"), optimize=True)
    cratered_moon().save(path("Moon.bmp"))
    g = lava_planet()
    g[0].save(path("Lava planet.gif"), save_all=True, append_images=g[1:], duration=80, loop=0, optimize=False)
    for name in ("Blue planet.jpg", "Ice giant.png", "Moon.bmp", "Lava planet.gif"):
        print(name, os.path.getsize(path(name)))
