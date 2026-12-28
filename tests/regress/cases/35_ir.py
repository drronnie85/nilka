"""ІЧ: пакет ir — усі протоколи туди й назад через піни (модуль або плата), файли .ir, застосунок: готовий пульт, код, запис."""
import io
import pathlib
import zipfile

BOARDS = ("knob", "lilka", "cardputer")
SRC = pathlib.Path(__file__).resolve().parents[4] / "nilka_pkgs" / "packages" / "ir"
PINS = {"knob": ("EXT 4", "EXT 5"), "lilka": ("P3", "P5"), "cardputer": ("IR", "G1")}


def run(t):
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
print("load", #l, l[1].name, ir.describe(l[1]), l[2].name, l[2].frequency, l[2].duty, l[2].data)
print("notir", ir.load("/tmp/trip.lua"))
""" % (tx, rx))
    out = t.sh.run("lua /tmp/trip.lua", [(r"Allow\?.*\] ", "y"), (r"Remember\?.*\] ", "n")], timeout=25)
    t.has(out, r"trips\s+18\s+bad\s+0", out)
    t.has(out, r"raw\s+true", out)
    t.has(out, r"same\s+true", out)
    t.has(out, r"long\s+nil\s+too many pulses", out)
    t.has(out, r"save\s+true", out)
    t.has(out, r"load\s+2\s+A\s+NEC 4:8\s+Б 2\s+36000\s+0.5\s+1 2 3", out)
    t.has(out, r"notir\s+nil\s+not an .ir file", out)

    t.lua('screensaver.wake(600) ui.launch("/usr/apps/ir/remote.lua")')
    t.open("Add a remote")
    t.open("Ready for a TV")
    t.open("Samsung")
    t.see("Power")
    t.shot("remote")
    t.open("Power")
    if t.board != "cardputer":  # вбудованого світлодіода немає — застосунок просить пін
        t.see("transmitter pin")
    t.open("Enter a code")
    t.open("^NEC$")
    t.enter("4")
    t.enter("8")
    t.see("NEC 4:8")
    t.open("Save")
    t.enter("LG power")
    t.see("LG power")
    t.open("Learn a button")
    t.see("receiver")
    t.answer(False)
    # Запис: приймач вибрано, з пульта прийшов той самий код, що його передала кнопка Power
    t.back(2)
    t.lua(f"""sys.set_app_config("/usr/apps/ir/remote.lua", "tx", "{tx}") sys.set_app_config("/usr/apps/ir/remote.lua", "rx", "{rx}")""")
    t.sh.run(f"""lua -e 'sys.set_app_config("/usr/apps/ir/remote.lua", "tx", "{tx}") sys.set_app_config("/usr/apps/ir/remote.lua", "rx", "{rx}")'""")
    t.lua('ui.launch("/usr/apps/ir/remote.lua")')
    t.open("Samsung")
    t.open("Power")
    t.open("Learn a button")
    t.see("Samsung32 7:2")
    t.open("Save")
    t.enter("Learned")
    t.see("Learned")
    saved = t.read("/home/nilka/appdata/usr/apps/ir/remote/data/remotes/Samsung.ir")
    saved = saved.decode("utf-8") if isinstance(saved, bytes) else saved
    t.has(saved, r"(?s)name: Power.*command: 02 00 00 00.*name: LG power\s+type: parsed\s+protocol: NEC\s+address: 04 00 00 00\s+command: 08")
    t.has(saved, r"name: Learned\s+type: parsed\s+protocol: Samsung32\s+address: 07 00 00 00\s+command: 02")
    t.back()
    t.see("Samsung")
