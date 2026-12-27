"""Без PSRAM: короткий звук — стиснутий у пам'яті, довгий — з файлу (не більше двох): новий лунає, стихає той, кому лишилось найменше."""
import io
import wave

BOARDS = ("cardputer",)


def tone(ms):
    buf = io.BytesIO()
    with wave.open(buf, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(22050)
        w.writeframes(b"\x00\x10" * (22050 * ms // 1000))
    return buf.getvalue()


def run(t):
    t.write("/sd/tiny.wav", tone(400))
    t.write("/sd/short.wav", tone(900))
    t.write("/sd/long.wav", tone(3000))
    out = t.lua("""
local short, long = audio.load("/sd/short.wav"), audio.load("/sd/long.wav")
local a, b = audio.play(long), audio.play(short)
local c = audio.play(short)
print("third", c ~= nil, "long", audio.playing(a), "short", audio.playing(b))
local missed = 0
for i = 1, 20 do if not audio.play(short) then missed = missed + 1 end sys.sleep(20) end
print("missed", missed, "long", audio.playing(a))
local loop = audio.play(long, {loop = true})
for i = 1, 5 do audio.play(short) end
print("loop", audio.playing(loop))
audio.stop()
local tiny, n = audio.load("/sd/tiny.wav"), 0
local v = audio.play(long)
for i = 1, 6 do if audio.play(tiny) then n = n + 1 end end
sys.sleep(200)
print("tiny", n, tiny.channels, tiny.frames, audio.playing(v), audio.playing())
audio.stop(v)
sys.sleep(600)
print("over", audio.playing())
local l = audio.play(tiny, {loop = true, speed = 3})
sys.sleep(600)
print("looped", audio.playing(l))
""", 20)
    t.has(out, r"third\s+true\s+long\s+true\s+short\s+false")
    t.has(out, r"missed\s+0\s+long\s+true")
    t.has(out, r"loop\s+true")
    t.has(out, r"tiny\s+6\s+1\s+8820\s+true\s+true")
    t.has(out, r"over\s+false")
    t.has(out, r"looped\s+true")
