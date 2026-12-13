-- @name    vibrate
-- @desc    Vibration motor pulse
-- @author  nilka
-- @version 1.0

-- vibrate [MS [STRENGTH]] | vibrate -e EFFECT   (ефекти: click sharp bump double triple tick buzz alert)
local getopt = require("getopt")
local opts, a = getopt(arg, {
    usage = "vibrate [MS [STRENGTH 0..100]] | vibrate -e EFFECT",
    {"e", "effect", "effect: click sharp bump double triple tick buzz alert", arg = "EFFECT"},
    max = 2,
})
if not (vibro and vibro.available) then
    io.stderr:write("vibrate: no vibration motor\n")
    os.exit(1)
end
if opts.effect then
    if not pcall(vibro.play, opts.effect) then
        io.stderr:write("vibrate: unknown effect " .. opts.effect .. "\n")
        os.exit(2)
    end
    sys.sleep(300)
    return
end
local ms = tonumber(a[1]) or 200
local strength = tonumber(a[2]) or 100
if ms <= 0 or ms > 5000 or strength < 0 or strength > 100 then
    io.stderr:write("vibrate: bad value\n")
    os.exit(2)
end
vibro.pulse(math.floor(ms), math.floor(strength))
sys.sleep(ms)
