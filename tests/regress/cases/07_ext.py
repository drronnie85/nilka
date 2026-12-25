"""Модуль розширення (вигаданий): лічильник обміну росте лише від корисної роботи."""


def run(t):
    out = t.lua("""
ext.set_enabled(true)
if not ext.status().paired then ext.pair() end
for _ = 1, 60 do if ext.status().state == "connected" then break end sys.sleep(200) end
sys.sleep(1500)
local a = ext.status() sys.sleep(1500) local b = ext.status()
print("state", b.state)
print("frames", b.sent > a.sent and b.received > a.received)
print("idle", b.activity - a.activity)
for _ = 1, 5 do ext.read("EXT 7") end
print("busy", ext.status().activity - b.activity)
""", 25)
    t.has(out, r"state\s+connected")
    t.has(out, r"frames\s+true")
    t.has(out, r"idle\s+0\b", "службові кадри не рахуються")
    t.has(out, r"busy\s+10\b", "5 запитів і 5 відповідей")
