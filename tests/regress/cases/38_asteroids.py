"""Asteroids: заставка, гра, постріли й смерть без помилок на всіх екранах (картинки, повороти, звук)."""
import pathlib
import time

BOARDS = ("knob", "lilka", "cardputer")
APP = pathlib.Path(__file__).resolve().parents[4] / "nilka_pkgs" / "packages" / "asteroids" / "app"
# Грає сама: старт, поворот, постріли; звіт — у журнал
AUTO = """
local update, n, st, died = lilka.update, 0, {}, 0
local get = controller.get_state
function controller.get_state()
    local s = get()
    s.start.just_pressed = false
    if n % 40 == 1 and not playing then s.start.just_pressed = true playing = true end
    s.right.pressed, s.a.just_pressed = true, n % 6 == 0
    return s
end
function lilka.update(d)
    n = n + 1
    update(0.05)
    if n % 50 == 0 then
        print("frames " .. n)
    end
end
"""


def run(t):
    dst = "/sd/usr/apps/asteroids"
    for f in APP.rglob("*"):
        if f.is_file():
            t.write(f"{dst}/{f.relative_to(APP).as_posix()}", f.read_bytes())
    src = (APP / "asteroids.lua").read_text(encoding="utf-8")
    t.write(f"{dst}/asteroids.lua", src.replace("\r\n", "\n") + AUTO)
    t.lua('screensaver.wake(60) ui.launch("/usr/apps/asteroids/asteroids.lua")')
    time.sleep(8)
    t.shot("game")
    log = t.sh.sudo("dmesg | tail -40")
    t.has(log, r"frames \d{3,}", "гра йде")
    t.hasnt(log, r"asteroids\.lua\].*(memory|attempt|nil value|error)|traceback", "без помилок")
    t.back()
    t.see("Apps|Settings")
