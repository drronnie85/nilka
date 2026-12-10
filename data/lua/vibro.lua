-- Підбір режиму вібромотора (DRV2605). Вибери режим, потім пробуй ефекти: у правильному режимі
-- click, double і triple мають чітко відрізнятися. Режим діє до перезавантаження.
if not vibro.available then
    ui.alert("Vibro", "No vibration motor")
    return
end

local R = {LIBRARY = 0x03, RATED = 0x16, OD = 0x17, FEEDBACK = 0x1A, CONTROL1 = 0x1B, CONTROL3 = 0x1D, OL_PERIOD = 0x20}

local function erm(open)
    vibro._reg(R.LIBRARY, 1)
    vibro._reg(R.RATED, 0x84)
    vibro._reg(R.OD, 0x92)
    vibro._reg(R.FEEDBACK, 0x26)
    vibro._reg(R.CONTROL1, 0x93)
    vibro._reg(R.CONTROL3, open and 0xA8 or 0x88)
end

local function lra(hz) -- hz = nil — closed loop (автотрекінг резонансу)
    vibro._reg(R.LIBRARY, 6)
    vibro._reg(R.RATED, 0x68)
    vibro._reg(R.OD, 0x89)
    vibro._reg(R.FEEDBACK, 0xA6)
    vibro._reg(R.CONTROL1, 0x93)
    if hz then
        vibro._reg(R.OL_PERIOD, math.floor(1e6 / hz / 98.46 + 0.5))
        vibro._reg(R.CONTROL3, 0x89)
    else
        vibro._reg(R.CONTROL3, 0x88)
    end
end

local items = {
    "Mode: ERM open loop", "Mode: ERM closed loop", "Mode: LRA closed loop",
    "Mode: LRA 150 Hz", "Mode: LRA 175 Hz", "Mode: LRA 205 Hz", "Mode: LRA 235 Hz",
    "Click (1)", "Double (10)", "Triple (12)", "Tick (24)", "Soft bump (7)", "Buzz (47)", "Pulse 200 ms",
}
local actions = {
    function() erm(true) end, function() erm(false) end, function() lra(nil) end,
    function() lra(150) end, function() lra(175) end, function() lra(205) end, function() lra(235) end,
    function() vibro.play(1) end, function() vibro.play(10) end, function() vibro.play(12) end,
    function() vibro.play(24) end, function() vibro.play(7) end, function() vibro.play(47) end,
    function() vibro.pulse(200, 100) end,
}

ui.menu("Vibro test", items, function(i)
    actions[i]()
    if i <= 7 then
        ui.notify(items[i]:sub(7), 1200)
    else
        sys.sleep(600)
        ui.notify(string.format("status 0x%02x", vibro._reg(0x00)), 1200)
    end
end)
