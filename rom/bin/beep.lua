-- @name    beep
-- @desc    Beep: buzzer or speaker tone
-- @author  nilka
-- @version 1.0

-- beep [-f HZ] [-l MS] [-r N] [-d MS]  — як beep у Linux: частота, тривалість, повтори, пауза між ними
local getopt = require("getopt")
local opts = getopt(arg, {
    usage = "beep [-f HZ] [-l MS] [-r N] [-d MS]",
    {"f", "freq", "frequency, Hz (default 1000)", arg = "HZ"},
    {"l", "length", "length, ms (default 200)", arg = "MS"},
    {"r", "repeat", "repeat N times", arg = "N"},
    {"d", "delay", "pause between beeps, ms (default 100)", arg = "MS"},
    max = 0,
})
local f = tonumber(opts.freq) or 1000
local l = tonumber(opts.length) or 200
local r = tonumber(opts["repeat"]) or 1
local d = tonumber(opts.delay) or 100
if f < 20 or f > 20000 or l <= 0 or l > 10000 or r < 1 then
    io.stderr:write("beep: bad value\n")
    os.exit(2)
end
local play
if buzzer and buzzer.available then
    play = function() buzzer.play(math.floor(f), math.floor(l)) end
elseif audio and audio.available then
    play = function() audio.tone(f, math.floor(l)) end
else
    io.stderr:write("beep: no buzzer or speaker\n")
    os.exit(1)
end
for i = 1, r do
    play()
    sys.sleep(l)
    if i < r then sys.sleep(d) end
end
