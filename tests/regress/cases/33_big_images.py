"""Картинки з файлу й завантаження (display.image_file, http.download: з PSRAM — у фоні, без неї — застосунок закривається); Tracker на них."""
import pathlib
import http.server
import random
import struct
import threading
import time
import zlib

BOARDS = ("knob", "cardputer")
REPO = pathlib.Path(__file__).resolve().parents[4] / "nilka_pkgs" / "packages"


def png(w, h, kind, depth, rows, pal=b""):
    """rows — байти рядків без фільтра; фільтри чергуються 0..4, IDAT — шматками."""
    bpp = max(1, {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[kind] * depth // 8)
    out, prev = b"", bytes(len(rows[0]))
    for y, r in enumerate(rows):
        f, line = y % 5, bytearray()
        for i, v in enumerate(r):
            a, b, c = r[i - bpp] if i >= bpp else 0, prev[i], prev[i - bpp] if i >= bpp else 0
            p = a + b - c
            pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
            paeth = a if pa <= pb and pa <= pc else b if pb <= pc else c
            line.append((v - (0, a, b, (a + b) // 2, paeth)[f]) & 255)
        out += bytes([f]) + line
        prev = r
    chunk = lambda n, d: struct.pack(">I", len(d)) + n + d + struct.pack(">I", zlib.crc32(n + d))
    z = zlib.compress(out, 9)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, depth, kind, 0, 0, 0)) + chunk(b"tEXt", b"a\0b") +
            (chunk(b"PLTE", pal) if pal else b"") + b"".join(chunk(b"IDAT", z[i:i + 5000]) for i in range(0, len(z), 5000)) + chunk(b"IEND", b""))


def to332(r, g, b):
    return (r & 0xE0) | (g & 0xE0) >> 3 | b >> 6


def run(t):
    lite = t.board == "cardputer"
    rnd = random.Random(1)
    pal = bytes(rnd.randrange(256) for _ in range(768))
    col = lambda i: to332(*pal[i * 3:i * 3 + 3])

    # Усі фільтри й типи PNG. Перша схожа на тайл OSM: повтори далеко назад (вікно 32 КБ), 256 кольорів
    base = [bytes(rnd.randrange(256) if x % 7 == 0 else (x // 9 + y // 5) % 256 for x in range(256)) for y in range(90)]
    rows = [base[y % 90] for y in range(256)]
    rgb = [bytes(rnd.randrange(256) for _ in range(37 * 3)) for _ in range(20)]
    rgba = [bytes(rnd.randrange(256) for _ in range(9 * 4)) for _ in range(11)]
    nib = [bytes(rnd.randrange(256) for _ in range(8)) for _ in range(12)]
    pics = {
        "pal": (256, 256, png(256, 256, 3, 8, rows, pal), [col(v) for r in rows for v in r]),
        "rgb": (37, 20, png(37, 20, 2, 8, rgb), [to332(*r[i:i + 3]) for r in rgb for i in range(0, 111, 3)]),
        "rgba": (9, 11, png(9, 11, 6, 8, rgba), [to332(*r[i:i + 3]) for r in rgba for i in range(0, 36, 4)]),
        "nib": (15, 12, png(15, 12, 3, 4, nib, pal[:48]), [col(r[x // 2] >> (0 if x & 1 else 4) & 15) for r in nib for x in range(15)]),
    }
    hits = []

    class Tiles(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            name = self.path.strip("/").split(".")[0]
            hits.append(name)
            body = pics[name][2] if name in pics else pics["pal"][2][:9000] if name == "cut" else b""
            self.send_response(200 if body else 404)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def log_message(self, *a):
            pass

    srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Tiles)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    rom = t.path("/sd").parent.parent / "rom" / "apps"  # своя адреса заборонена застосункам, а /rom — ні
    # Один код на всіх платах; журнал — у файл: без PSRAM застосунок посередині перезапускається
    (rom / "dl.lua").write_text(f"""nilka.need_gui()
local D = fs.cache_dir() .. "/"
local names = {{"pal", "rgb", "rgba", "nib", "cut", "no"}}
local function log(s) local f = io.open(D .. "log", "a") f:write(s, "\\n") f:close() end
log("start")
local first, seen = true, {{}}
while true do
    display.clear(0)
    local miss, busy = 0, false
    for i, n in ipairs(names) do
        local ok, why = display.image_file(D .. n .. ".pic", i * 9, 20)
        busy = busy or why == "loading"
        if why == "missing" then miss = miss + 1 end
        if seen[n] ~= why or ok and not seen[n .. "+"] then log(n .. " " .. tostring(ok or why)) end
        seen[n], seen[n .. "+"] = why, ok
    end
    display.render()
    local left, bad = http.downloading()
    if bad then log("bad " .. bad) end
    if miss > 0 and left == 0 and not busy then
        local ok, err = http.download{{url = "http://127.0.0.1:{srv.server_port}/%s.png", image = D .. "%s.pic", names = names, title = "Loading"}}
        if not ok and err ~= "busy" and err ~= seen.err then seen.err = err log("refused " .. err) end
    end
    util.sleep(0.1)
end
""", encoding="utf-8")
    t.lua('ui.launch("/rom/apps/dl.lua")')
    cache = lambda: next(iter(t.path("/sd/home/nilka/appdata").rglob("log"))).parent
    log = lambda: (cache() / "log").read_text(encoding="utf-8").split("\n")
    t.wait(lambda: any(t.path("/sd/home/nilka/appdata").rglob("log")) and "refused no WiFi" in log(), "без WiFi не завантажує", 15)
    t.equal(hits, [], "без WiFi запитів немає")
    t.sh.sudo("wifi connect nilka-home password")
    t.wait(lambda: "refused HTTP 404" in log() and "nib true" in log() and (lite or "cut damaged" in log()), "усе, що можна, завантажено", 25)
    got = log()
    t.equal(got.count("start"), 2 if lite else 1, "перезапуск лише без PSRAM")
    for n in pics:
        t.check(f"{n} true" in got, f"{n}: намальовано")
        w, h, body, want = pics[n]
        t.check((cache() / f"{n}.pic").read_bytes() == (b"NRAW" + struct.pack("<HH", w, h) + bytes(want) if lite else body), f"{n}: файл")
    t.check(not (cache() / "cut.pic").exists() if lite else "cut damaged" in got, "обрізана — не картинка")
    t.equal(hits.count("no"), 1, "невдале не просить по колу")
    t.equal([p.name for p in cache().iterdir() if p.name.endswith((".part", ".tmp"))], [], "тимчасових немає")
    t.shot("pics")
    t.back()
    t.see("Apps|Settings")
    srv.shutdown()
    t.sh.sudo("wifi off")

    # Tracker: тайли вже на картці, мережа не потрібна
    app = "/sd/usr/apps/tracker"
    t.sh.sudo("pkg install -f " + t.package("tracker", 'return {name = "tracker", version = "1", main = "tracker.lua"}', {"x": "x"}))
    for f in (REPO / "tracker" / "app").rglob("*"):
        if f.is_file():
            t.write(f"{app}/{f.relative_to(REPO / 'tracker' / 'app').as_posix()}", f.read_bytes())
    t.write("/sd/usr/lib/gps.lua", (REPO / "gps" / "lib" / "gps.lua").read_bytes())
    t.sh.run("perm deny tracker net")
    t.sh.run("perm allow tracker gps")
    tiles = "/sd/home/nilka/appdata/usr/apps/tracker/cache/tiles"
    for x in (4789, 4790, 4791):
        for y in (2760, 2761, 2762, 2763):
            r = [bytes(((i // 32 + j // 32) % 2) * 3 + (x + y) % 3 for i in range(256)) for j in range(256)]
            t.write(f"{tiles}/13/{x}/{y}.png", b"NRAW" + struct.pack("<HH", 256, 256) + bytes(col(v) for q in r for v in q) if lite else png(256, 256, 3, 8, r, pal))
    pic = lambda n: (t.shot(n), t.path("/sd").parent.parent.joinpath(n + ".bmp").read_bytes())[1]
    t.lua('ui.launch("/usr/apps/tracker/tracker.lua")')
    time.sleep(3)
    shots = [pic("map")]
    for keys in ("kbd 4f", "kbd 2d", "kbd 2e"):  # праворуч, -, +
        t.sim(keys)
        time.sleep(1.5)
        shots.append(pic("map" + keys[-2:]))
        t.check(shots[-1] != shots[-2], f"{keys}: мапа змінилась")
    t.check(t.alive(), "живий")
    t.back()
    t.see("Apps|Settings")
