"""gps: бібліотека читає порт сама, поки сервіс вимкнено, а увімкнули — бере в нього; програмі досить дозволу gps."""
import pathlib

BOARDS = ("knob", "cardputer")
PKGS = pathlib.Path(__file__).resolve().parents[4] / "nilka_pkgs" / "pkgs"


def run(t):
    z = max(PKGS.glob("gps-*.zip"), key=lambda p: [int(x) for x in p.stem.split("-")[1].split(".")])
    t.write("/tmp/gps.zip", z.read_bytes())
    t.sh.sudo("pkg install /tmp/gps.zip")
    t.sh.sudo("service gps stop")
    t.sh.sudo("service gps disable")
    out = t.lua("""
local gps = require("gps")
print("off", gps.read().state) gps.close()
sys.set_app_config(gps.APP, "rx", "G1") sys.set_app_config(gps.APP, "baud", "9600")
local function sum(s) local x = 0 for i = 1, #s do x = x ~ s:byte(i) end return string.format("$%s*%02X\\r\\n", s, x) end
local data = sum("GPGGA,101010.00,5026.97180,N,03031.52220,E,1,08,1.2,150.0,M,,M,,") .. sum("GPRMC,101010.00,A,5026.97180,N,03031.52220,E,10.0,90.0,,,,A")
local ended = 0
util = {free_ram = function() return 200 * 1024 end} -- скільки «вільно» в симуляторі, залежить від плати
ext = {pin = function(p) return p end, ready = function() return true end, uart_begin = function() return 1 end,
  uart_end = function() ended = ended + 1 end, uart_available = function() return #data end, error = function() end,
  uart_read = function(_p, n) local s = data:sub(1, n) data = data:sub(n + 1) return s end}
for i = 1, 8 do gps.read() sys.sleep(120) end
local lat, lon = gps.position()
print("at", lat and string.format("%.4f %.4f", lat, lon), gps.read().sats, gps.text())
gps.close() print("closed", ended)""", 15)
    for s in ("off\tno_pin", "at\t50.4495 30.5254\t8", "closed\t1"):
        t.check(s in out, f"{s!r}: {out}")
    t.sh.sudo("service gps start")
    t.wait(lambda: "running" in t.sh.run("service gps"), "сервіс працює")
    out = t.lua('local g = require("gps") print("st", g.read().state)')
    t.check("st\t" in out and "off" not in out, f"від сервісу: {out}")
    t.lua('ui.launch("/usr/apps/gps/gps.lua")')
    t.see("Lat|Широта")

    # Без сервісу застосунок читає порт сам. Його папка теж зветься gps: бібліотека не має знайти замість себе його скрипт
    t.sh.sudo("service gps stop")
    t.sh.run("perm allow gps pins")
    t.lua('sys.set_app_config("/usr/apps/gps/gps.lua", "rx", "EXT 1")')
    t.lua('ui.launch("/usr/apps/gps/gps.lua")')
    t.see("Module offline|Модуль не на|Turn WiFi off|Вимкніть WiFi") # друге — плата без PSRAM
    t.sh.run("perm ask gps pins")

    # Чужому застосунку налаштування GPS видно лише з дозволом gps (@provides ... config); з ним і порт — на тих самих пінах, без дозволу pins
    t.sh.sudo("pkg install " + t.package("peek", 'return {name = "peek", version = "1", main = "peek.lua"}', {"peek.lua": """-- @permission gps "x"
nilka.need_gui()
local c = sys.app_config("/usr/apps/gps/gps.lua")
local f = io.open(fs.cache_dir() .. "/seen", "w") f:write(c and c.rx or "closed")
for _, p in ipairs{"EXT 1", "EXT 2"} do
  local port, why = ext.uart_begin(p, nil, 9600)
  f:write(" ", p, "=", why and why:find("permission") and "no" or "ok", port and ext.uart_available(port) and "" or "")
end
f:close()
"""}))
    t.lua('sys.set_app_config("/usr/apps/gps/gps.lua", "rx", "EXT 1")')
    for answer, want in (("deny", "closed EXT 1=no EXT 2=no"), ("allow", "EXT 1 EXT 1=ok EXT 2=no")):
        t.sh.run(f"perm {answer} peek gps")
        t.lua('ui.launch("/usr/apps/peek/peek.lua")')
        found = lambda: "".join(p.read_text(encoding="utf-8", errors="replace") for p in t.path("/home/nilka/appdata").rglob("seen"))
        t.wait(lambda: want in found(), f"{answer}: {want}")
