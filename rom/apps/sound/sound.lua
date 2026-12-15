-- @name    Sound
-- @desc    Volume, vibration, sound test
-- @author  nilka
-- @icon    volume
-- Системний застосунок (Settings -> Sound). Гучність і вібро — особисті (feedback.*), тест — audio / buzzer,
-- системні звуки — sounds.* (особисті: вихід і звук кожної події — з теми / вимк / файл / RTTTL).

nilka.need_gui() -- графічний: з оболонки — помилка

-- Системні звуки --------------------------------------------------------------------------------------------
local EVENTS = {
  {"notify", "bell", "Notifications"}, {"error", "warning", "Errors"},
  {"charge", "charge", "Charger connected"}, {"discharge", "usb", "Charger disconnected"},
  {"battery_low", "battery", "Low battery"}, {"screenshot", "image", "Screenshot"},
  {"connect", "bluetooth", "Device connected"}, {"disconnect", "close", "Device disconnected"},
}
local OUTPUTS = {"auto", "speaker", "buzzer", "off"}
local OUTPUT_NAMES = {auto = "Auto", speaker = "Speaker", buzzer = "Buzzer", off = "Off"}

local function outputs() -- що є на пристрої
  local t = {"auto"}
  if audio.available then t[#t + 1] = "speaker" end
  if buzzer.hardware then t[#t + 1] = "buzzer" end
  t[#t + 1] = "off"
  return t
end

local function value_of(ev)
  local v = sounds.get(ev)
  if v == "" then return _("theme") end
  if v == "off" then return _("off") end
  if v:sub(1, 1) == "/" then return v:match("[^/]+$") or v end
  return "RTTTL"
end

local function preview(ev, v)
  local ok, err = sounds.preview(ev, v)
  if not ok then ui.notify(err or _("Cannot play"), 2500, "silent") end
end

local function event_menu(e)
  local ev, title = e[1], _(e[3])
  local m = ui.Menu(title)
  local function build(m)
    m:clear()
    local cur = sounds.get(ev)
    local function mark(on) return on and "\u{F00C}" or nil end
    m:add("play", _("Play"), function() preview(ev) end)
    m:separator()
    m:add("tint", _("From theme"), mark(cur == ""), function(m)
      sounds.set(ev, "")
      preview(ev)
      build(m)
    end)
    m:add("mute", _("Off"), mark(cur == "off"), function(m)
      sounds.set(ev, "off")
      build(m)
    end)
    if audio.available then
      m:add("file", _("File…"), cur:sub(1, 1) == "/" and cur:match("[^/]+$") or nil, function(m)
        local p = ui.pick_file(title, cur:sub(1, 1) == "/" and cur or nil, {"wav", "mp3", "mod", "mid", "midi"})
        if p then
          sounds.set(ev, p)
          preview(ev)
          build(m)
        end
      end)
    end
    m:add("edit", _("Melody (RTTTL)…"), mark(cur ~= "" and cur ~= "off" and cur:sub(1, 1) ~= "/"), function(m)
      local def = (cur ~= "" and cur ~= "off" and cur:sub(1, 1) ~= "/") and cur or sounds.builtin(ev)
      local t = ui.input(_("RTTTL"), def)
      if t and t ~= "" then
        local ok, err = rtttl.parse(t)
        if not ok then
          ui.alert(_("RTTTL"), err)
        else
          sounds.set(ev, t)
          preview(ev)
          build(m)
        end
      end
    end)
  end
  build(m)
  m:show()
end

local function system_sounds()
  local m = ui.Menu(_("System sounds"))
  local items = {}
  local out_i
  out_i = m:add("audio", _("Output"), _(OUTPUT_NAMES[sounds.output()]), function(m)
    local list, cur = outputs(), sounds.output()
    local nxt = list[1]
    for k, o in ipairs(list) do
      if o == cur then nxt = list[k % #list + 1] end
    end
    sounds.set_output(nxt)
    m:set_value(out_i, _(OUTPUT_NAMES[nxt]))
  end)
  m:separator()
  for _i, e in ipairs(EVENTS) do
    items[e[1]] = m:add(e[2], _(e[3]), value_of(e[1]), function() event_menu(e) end)
  end
  m.on_show = function(m)
    for ev, i in pairs(items) do m:set_value(i, value_of(ev)) end
  end
  m:show()
end

local m = ui.Menu(_("Sound"))
local vol_i, vib_i

local function refresh(m)
  if vol_i then m:set_value(vol_i, feedback.volume()) end
  if vib_i then m:set_value(vib_i, feedback.vibro() and _("on") or _("off")) end
end

if audio.available then
  -- Повзунок: значення — прямо в меню (зберігає feedback із затримкою), на кожну зміну — короткий тон
  vol_i = m:slider("volume", _("Volume"), {min = 0, max = 100, step = 5, value = feedback.volume(), unit = "%"},
    function(m, i, v)
      feedback.set_volume(v)
      audio.tone(880, 60, "sine", 60)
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
if sounds.available then
  m:add("bell", _("System sounds"), system_sounds)
end
if buzzer.hardware then
  m:add("bell", _("Test buzzer"), function()
    buzzer.play_melody({{523, 8}, {659, 8}, {784, 8}, {1047, 4}}, 160)
  end)
end
refresh(m)
m:show()
