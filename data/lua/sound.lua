-- Перевірка звуку, баззера і вібро. Меню: вибрати пункт — тап / A; Back — вихід.
local caps = sys.caps()
print(string.format("audio %s, buzzer %s%s, vibro %s", tostring(caps.audio), tostring(caps.buzzer),
    buzzer.hardware and " (hw)" or "", tostring(caps.vibro)))

local boom = audio.available and audio.load("/flash/lua/asteroids/resources/boom.wav")
local tune = {
    {notes.E5, 8}, {notes.E5, 8}, {notes.REST, 8}, {notes.E5, 8}, {notes.REST, 8}, {notes.C5, 8}, {notes.E5, 4},
    {notes.G5, 4}, {notes.REST, 4}, {notes.G4, 4},
}

local items, actions = {}, {}
local function add(name, fn, ok)
    if ok then
        items[#items + 1] = name
        actions[#actions + 1] = fn
    end
end

add("Sine 440 Hz", function() audio.tone(440, 600, "sine", 60) end, audio.available)
add("Chord", function()
    audio.tone(notes.C4, 900, "triangle", 40)
    audio.tone(notes.E4, 900, "triangle", 40)
    audio.tone(notes.G4, 900, "triangle", 40)
end, audio.available)
add("Siren", function()
    local v = audio.tone(400, 0, "saw", 35)
    for i = 0, 60 do
        audio.freq(v, 600 + 300 * math.sin(i / 6))
        sys.sleep(25)
    end
    audio.stop(v)
end, audio.available)
add("Noise", function() audio.tone(4000, 400, "noise", 40) end, audio.available)
add("WAV boom", function() if boom then boom:play() end end, boom ~= nil)
add("Route 1 (GPIO0)", function() audio._route(1); audio.tone(440, 800, "sine", 60) end, audio.available)
add("Route 0 (GPIO0)", function() audio._route(0); audio.tone(440, 800, "sine", 60) end, audio.available)
add("Melody (buzzer)", function() buzzer.play_melody(tune, 200) end, buzzer.available)
add("Vibro click", function() vibro.play("click") end, vibro.available)
add("Vibro double", function() vibro.play("double") end, vibro.available)
add("Vibro pulse 300 ms", function() vibro.pulse(300, 80) end, vibro.available)

if #items == 0 then
    ui.alert("Sound", "No audio, buzzer or vibro on this device")
    return
end

-- Меню не закривається: вибір — actions[i](), Back — вихід
ui.menu("Sound test", items, function(i) actions[i]() end)
