-- @name    Sound
-- @desc    Volume, vibration, sound test
-- @author  nilka
-- @icon    volume
-- Системний застосунок (Settings -> Sound). Гучність і вібро — особисті (feedback.*), тест — audio / buzzer.

nilka.need_gui() -- графічний: з оболонки — помилка

local m = ui.Menu(_("Sound"))
local vol_i, vib_i

local function refresh(m)
  if vol_i then m:set_value(vol_i, feedback.volume() .. "%") end
  if vib_i then m:set_value(vib_i, feedback.vibro() and _("on") or _("off")) end
end

if audio.available then
  vol_i = m:add("volume", _("Volume"), "", function(m) -- тап — +10 по колу
    local v = feedback.volume() + 10
    feedback.set_volume(v > 100 and 0 or v)
    audio.tone(880, 120, "sine", 60)
    refresh(m)
  end)
end
if vibro.available then
  vib_i = m:add("bell", _("Vibration"), "", function(m)
    feedback.set_vibro(not feedback.vibro())
    if feedback.vibro() then vibro.play("click") end -- увімкнули — один раз; вимкнули — тиша
    refresh(m)
  end)
end
-- Динамік/навушники (audio) і справжній баззер — окремо; без баззера buzzer емулюється через audio
if audio.available then
  m:add("audio", _("Test sound"), function()
    local notes = {523.25, 659.25, 783.99, 1046.5}
    for k, f in ipairs(notes) do
      audio.tone(f, k == #notes and 400 or 180, "sine", 70)
      sys.sleep(190)
    end
  end)
end
if buzzer.hardware then
  m:add("bell", _("Test buzzer"), function()
    buzzer.play_melody({{523, 8}, {659, 8}, {784, 8}, {1047, 4}}, 160)
  end)
end
refresh(m)
m:show()
