"""ext.pulse_in: один імпульс, count, пуск датчика, пачка до тиші; помилки; старої pulse_capture немає."""
BOARDS = ("knob", "lilka", "cardputer")
PINS = {"knob": ("EXT 4", "EXT 5"), "lilka": ("P6", "P7"), "cardputer": ("G1", "G2")}


def run(t):
    a, b = PINS[t.board]
    if t.board == "knob":
        t.lua("""ext.set_enabled(true) if not ext.status().paired then ext.pair() end
for _ = 1, 60 do if ext.status().state == "connected" then break end sys.sleep(200) end""", 20)
    t.write("/tmp/pulse.lua", """
local A, B = "%s", "%s"
local function j(d, f) return d and table.concat(d, " ") .. " / " .. tostring(f) end
print("one", ext.pulse_in(A, 1), ext.pulse_in(A, false, 500))
print("trigger", ext.pulse_in(A, {level = 1, trigger = B, timeout = 100}))
print("count", j(ext.pulse_in(A, {count = 5})))
print("low", j(ext.pulse_in(A, {count = 3, level = 0})))
local d = ext.pulse_in(A, {count = 200})
print("parts", #d, d[1], d[60], d[200])
ext.pulse_send(A, {100, 40000, 300}, {first_high = false})
print("long", j(ext.pulse_in(A, {count = 10})))
ext.pulse_send(A, {9000, 4500, 560})
print("burst", j(ext.pulse_in(A, {gap = 5000})))
print("same", ext.pulse_in(A, {level = 1, trigger = A}))
print("max", pcall(ext.pulse_in, A, {count = 201}))
print("bare", pcall(ext.pulse_in, A, {trigger = B}))
print("old", ext.pulse_capture)
""" % (a, b))
    out = t.sh.sudo("lua /tmp/pulse.lua", 30)
    t.has(out, r"one\s+1500\s+18500\s", out)
    t.has(out, r"trigger\s+1160\s", out)
    t.has(out, r"count\s+1500 18500 1500 18500 1500 / 1", out)
    t.has(out, r"low\s+18500 1500 18500 / 0", out)
    t.has(out, r"parts\s+200\s+1500\s+18500\s+18500", out)
    t.has(out, r"long\s+100 40000 300 / 0", out)
    t.has(out, r"burst\s+9000 4500 560 / 1", out)
    t.has(out, r"same\s+nil\s+trigger: same pin", out)
    t.has(out, r"max\s+false\s+.*count: 1\.\.200", out)
    t.has(out, r"bare\s+false\s+.*trigger needs", out)
    t.has(out, r"old\s+nil", out)
