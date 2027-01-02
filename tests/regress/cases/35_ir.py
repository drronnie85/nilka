"""ІЧ: пакет ir — усі протоколи туди й назад через піни (модуль або плата), файли .ir, застосунок: готовий пульт, код, запис."""
import io
import pathlib
import time
import zipfile

BOARDS = ("knob", "lilka", "cardputer")
VARIANTS = ("codes", "ready", "buttons", "files")
SRC = pathlib.Path(__file__).resolve().parents[4] / "nilka_pkgs" / "packages" / "ir"
PINS = {"knob": ("EXT 4", "EXT 5"), "lilka": ("P3", "P5"), "cardputer": ("IR", "G1")}


def run(t, part):
    tx, rx = PINS[t.board]
    z = io.BytesIO()
    with zipfile.ZipFile(z, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as f:
        for p in sorted(SRC.rglob("*")):
            if p.is_file():
                f.write(p, p.relative_to(SRC).as_posix())
    t.write("/sd/ir.zip", z.getvalue())
    if t.board == "knob":
        t.lua("""ext.set_enabled(true) if not ext.status().paired then ext.pair() end
for _ = 1, 60 do if ext.status().state == "connected" then break end sys.sleep(200) end""", 20)
    out = t.sh.sudo("pkg install -f /sd/ir.zip", 40)
    t.has(t.sh.run("pkg list"), r"(?m)^ir\b", out)
    t.sh.run("perm allow ir pins")

    if part == "codes":
        codes(t, tx, rx)
    else:
        remotes(t, part, tx, rx)


def codes(t, tx, rx):
    # Сигнал, переданий на tx, вигаданий приймач віддає на rx (без несучої, рівень навпаки)
    t.write("/tmp/trip.lua", """
local ir = require("ir")
local dev = ir.open{tx = "%s", rx = "%s"}
local bad = 0
local function trip(code)
  local ok, err = dev:send(code)
  local got, e2 = dev:receive{timeout = 2000}
  if not ok or not got or got.protocol ~= code.protocol or got.address ~= code.address or got.command ~= code.command then
    bad = bad + 1
    print("BAD", ir.describe(code), err or e2, got and ir.describe(got))
  end
end
local codes = {
  {"NEC", 0x04, 0x08}, {"NEC", 0xFF, 0x00}, {"NECext", 0xBF00, 0xF20D}, {"Samsung32", 7, 2}, {"SIRC", 1, 0x15}, {"SIRC", 31, 127},
  {"SIRC15", 0x97, 0x2E}, {"SIRC20", 0x1FFF, 1}, {"RC5", 0, 12}, {"RC5", 31, 63}, {"RC5", 21, 42}, {"RC5X", 5, 0x55}, {"RC6", 0, 12},
  {"RC6", 0xFF, 0xFF}, {"RC6", 0xA5, 0}, {"Kaseikyo", 0x200280, 0x3D0}, {"Kaseikyo", 0x3FFFFFF, 0x3FF}, {"JVC", 3, 0x17},
  {"RCA", 0xF, 0x54}, {"RCA", 3, 0}, {"NEC42", 0x1ABC, 0x5A}, {"NEC42", 7, 0xFF}, {"NEC42ext", 0x2ABCDEF, 0xBEEF},
}
for _i, c in ipairs(codes) do trip{protocol = c[1], address = c[2], command = c[3]} trip{protocol = c[1], address = c[2], command = c[3]} end
print("trips", #codes, "bad", bad)

-- Сирий довгий кадр (кондиціонер) з паузою, довшою за межу RMT
local d = {}
for i = 1, 301 do d[i] = i == 1 and 40000 or i %% 2 == 0 and 600 or 1300 end
print("raw", dev:send{frequency = 38000, data = table.concat(d, " ")})
local got = dev:receive{timeout = 2000}
print("same", got and got.data == table.concat(d, " "))
print("long", dev:send{data = ("500 "):rep(601)})

local list = {{name = "A", protocol = "NEC", address = 4, command = 8}, {name = "Б 2", frequency = 36000, duty = 0.5, data = "1 2 3"}}
print("save", ir.save("/tmp/x.ir", list))
local l = ir.load("/tmp/x.ir")
print("load", #l, l[1].name, ir.describe(l[1]), l[2].name, l[2].frequency, l[2].duty, ir.data(l[2]))
l[1].name = "довша назва"
print("again", ir.save(l[2].file, l), ir.data(l[2]), ir.data(ir.load(l[2].file)[2]), dev:send(l[2]))
print("notir", ir.load("/tmp/trip.lua"))
""" % (tx, rx))
    out = t.sh.run("lua /tmp/trip.lua", [(r"Allow\?.*\] ", "y"), (r"Remember\?.*\] ", "n")], timeout=25)
    t.has(out, r"trips\s+23\s+bad\s+0", out)
    t.has(out, r"raw\s+true", out)
    t.has(out, r"same\s+true", out)
    t.has(out, r"long\s+nil\s+too many pulses", out)
    t.has(out, r"save\s+true", out)
    t.has(out, r"load\s+2\s+A\s+NEC 4:8\s+Б 2\s+36000\s+0.5\s+1 2 3", out)
    t.has(out, r"again\s+true\s+1 2 3\s+1 2 3\s+true", out)
    t.has(out, r"notir\s+nil\s+not an .ir file", out)


def remotes(t, part, tx, rx):
    # База Flipper-IRDB на картці: дві групи пультів LG (NEC 4 — двічі, NECext — раз) і чужі файли поруч
    base = {}

    def ir(name, buttons):
        base[f"TVs/LG/{name}.ir"] = ("Filetype: IR signals file\r\nVersion: 1\r\n" + "".join(
            f"# \r\nname: {n}\r\ntype: parsed\r\nprotocol: {p}\r\naddress: {a}\r\ncommand: {c}\r\n" for n, p, a, c in buttons))
    lg = [("Power", "NEC", "04 00 00 00", "08 00 00 00"), ("VOL +", "NEC", "04 00 00 00", "02 00 00 00")]
    ir("LG_A", lg)
    ir("LG_B", lg + [("Vol_dn", "NEC", "04 00 00 00", "03 00 00 00"), ("MUTE", "NEC", "04 00 00 00", "09 00 00 00"),
                     ("Ch_next", "NEC", "04 00 00 00", "00 00 00 00"), ("Arw_up", "NEC", "04 00 00 00", "40 00 00 00")])
    ir("LG_C", [("Vol_up", "NECext", "00 BF 00 00", "0D F2 00 00")])
    base["ACs/Midea/AC_1.ir"] = base["TVs/LG/LG_C.ir"]
    for i in range(120):  # багато марок: без PSRAM меню — сторінками
        base[f"TVs/Brand{i:03}/x.ir"] = base["TVs/LG/LG_C.ir"]
    t.write("/sd/irdb/TVs/LG/LG_A.ir", base["TVs/LG/LG_A.ir"])  # для «З файлу .ir»
    zb = io.BytesIO()
    with zipfile.ZipFile(zb, "w", zipfile.ZIP_DEFLATED) as f:
        for k in sorted(base):
            f.writestr(k, base[k])
    t.write("/sd/irdb.zip", zb.getvalue())
    t.has(t.sh.run("unzip -l /sd/irdb.zip TVs/LG"), r"TVs/LG/LG_B\.ir\n.*TVs/LG/LG_C\.ir\n.* 3 files")
    app = "/usr/apps/ir/remote.lua"
    for f in (t.lua, lambda c: t.sh.run(f"lua -e '{c}'")):
        f(f"""sys.set_app_config("{app}", "tx", "{tx}") sys.set_app_config("{app}", "rx", "{rx}")""")
    t.sh.run("perm allow ir files")
    data = "/home/nilka/appdata/usr/apps/ir/remote/data/remotes/"

    def ready(page):
        t.open("Ready-made")
        t.open("TVs")
        if t.board == "cardputer":
            t.open(page)
        t.open("^LG$")

    def saved(name):
        s = t.read(data + name)
        return s.decode("utf-8") if isinstance(s, bytes) else s

    t.lua(f'screensaver.wake(600) ui.launch("{app}")')
    if part == "files":
        return from_files(t, saved)
    t.open("Add a remote")
    ready("^LG$|LG — |— Panasonic")
    if part == "buttons":
        return buttons(t, saved)
    t.open("Find by testing")
    t.answer(True)  # телевізор увімкнено
    t.see(r"Did the TV react\? 1/2")
    t.open("No, try")
    t.see(r"Did the TV react\? 2/2")
    t.open("Yes")
    time.sleep(1.5)
    t.shot("found")
    t.wait(lambda: t.read(data + "LG.ir"), "пульт збережено")
    t.has(saved("LG.ir"), "NECext")



def buttons(t, saved):
    def menu():
        t.sim({"knob": "tap 285 285", "lilka": "key 9", "cardputer": "kbd 2b"}[t.board])  # сектор меню | Start | Tab
    t.open("Choose the model")
    t.open("LG B")
    time.sleep(2.5)
    t.shot("remote")
    t.has(saved("LG B.ir"), r"(?s)VOL \+.*Arw_up")
    if t.board == "knob":
        t.sim("enc 1; wait 60; enc 1; wait 90")
        t.shot("volume")
        t.sim("drag 260 180 90 180")
        time.sleep(1)
        t.shot("digits")
        t.sim("drag 260 180 90 180")
        time.sleep(1)
        t.shot("media")
        t.sim("drag 260 180 90 180")
    elif t.board == "lilka":
        t.sim("key 6; key 0; key 8")
        time.sleep(0.6)
        t.shot("focus")
        t.sim("key 8")
        time.sleep(0.6)
        t.shot("digits")
        t.sim("key 8")
    else:
        t.sim("type m=;")
        time.sleep(0.9)
        t.shot("keys")
    time.sleep(0.5)

    # Кнопка пульта справді передає: запис чує її код
    menu()
    t.open("All buttons")
    t.open("MUTE")
    t.open("Learn a button")
    t.see("NEC 4:9")
    t.open("Save")
    t.enter("Learned")
    t.see("Learned")
    t.open("Enter a code")
    t.open("^NEC$")
    t.enter("4")
    t.enter("8")
    t.see("NEC 4:8")
    t.open("Save")
    t.enter("LG power")
    t.see("LG power")
    t.has(saved("LG B.ir"), r"(?s)name: Learned\s+type: parsed\s+protocol: NEC\s+address: 04 00 00 00\s+command: 09 00.*name: LG power\s+type: parsed\s+protocol: NEC\s+address: 04 00 00 00\s+command: 08")
    t.open("Delete remote")
    t.answer(True)
    t.gone("LG B")


def from_files(t, saved):
    # З файлу: наступного разу вибір відкриває ту саму теку; зайві пульти видаляються з головного меню
    def back():  # Cardputer — ` (Esc без Fn)
        time.sleep(0.6)
        t.sim("kbd 35") if t.board == "cardputer" else t.back()

    for again in (False, True):
        t.open("Add a remote")
        t.open("From an .ir file")
        if not again:
            for d in ("sd/", "irdb/", "TVs/", "^LG/"):
                t.open(d)
        t.open("LG_A.ir")
        time.sleep(2)
        back()
        t.see("^LG_A")
    t.has(saved("LG_A 2.ir"), "VOL")
    t.open("Delete remotes")
    t.open("LG_A 2")
    t.answer(True)
    time.sleep(1)
    t.gone("LG_A 2")
    time.sleep(1)
    back()
    t.gone("Delete this|^Yes$")
    time.sleep(1)
    t.open("^LG_A$")
    time.sleep(1.5)
    back()
    t.see("^LG_A$")
    back()
    time.sleep(1.5)
    t.gone("LG_A")  # вихід
