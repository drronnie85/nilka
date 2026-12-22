-- @name    Quick settings
-- @desc    Brightness, volume, WiFi and other everyday switches
-- @author  nilka
-- @icon    settings
-- Швидка панель: жест «налаштування» (справа ліворуч / D) звідусіль. Лише щоденне, усе діє на місці; решта — «Усі
-- параметри» (тека стола /rom/share/settings). Корінь позначено (m.settings): повторний жест повертає сюди.

nilka.need_gui() -- графічний: з оболонки — помилка

local SETTINGS = "/rom/share/settings" -- тека стола (ui.open("desktop", ...))
local function onoff(b) return b and _("on") or _("off") end

local m = ui.Menu(_("Quick settings"))
m.settings = true
local refresh = {} -- оновити значення: {пункт, функція}

local function item(icon, name, value, fn)
  local i = m:add(icon, name, value(), function(m, i)
    fn()
    m:set_value(i, value())
  end)
  refresh[#refresh + 1] = {i, value}
end

local unsaved -- яскравість: наживо, а зберігається раз на секунду / при виході
if ui.brightness() then
  m:slider("/rom/share/icons/sun.png", _("Brightness"), {min = 5, max = 100, step = 5, value = ui.brightness(), unit = "%"},
    function(m, i, v)
      ui.set_brightness(v, false)
      unsaved = v
    end)
  refresh[#refresh + 1] = {1, function() return unsaved or ui.brightness() end}
end
if audio.available then
  local i = m:slider("volume", _("Volume"), {min = 0, max = 100, step = 5, value = feedback.volume(), unit = "%"},
    function(m, i, v)
      feedback.set_volume(v)
      audio.tone(880, 60, "sine", 60)
    end)
  refresh[#refresh + 1] = {i, feedback.volume}
end

item("wifi", "WiFi", function()
  if not wifi.enabled() then return _("off") end
  return wifi.state() == "connected" and _("on") or "…"
end, function()
  ui.require_admin(wifi.set_enabled, not wifi.enabled())
end)

if btaudio.supported then -- навіть коли міст мовчить: сторінка скаже чому
  item("bluetooth", "Bluetooth", function()
    if not btaudio.available then return "—" end
    local st = btaudio.status()
    return st.state == "idle" and _("off") or _(st.state_name)
  end, function()
    local st = btaudio.status()
    if not btaudio.available or (st.state == "idle" and st.peer == "") then
      ui.launch("/rom/apps/bluetooth/bluetooth.lua", "audio") -- мосту немає / пристрою ще не вибрано
    elseif st.state ~= "idle" then
      ui.require_admin(btaudio.disconnect)
    else
      ui.require_admin(btaudio.connect_last)
    end
  end)
end

-- До перезапуску або вимкнення тут: ні заставки, ні вимкнення екрана
item("power", _("Keep screen on"), function() return onoff(screensaver.keep_on()) end, function()
  screensaver.keep_on(not screensaver.keep_on())
end)

m:add("tint", _("Theme"), function() ui.launch(SETTINGS .. "/Screen & sound/theme.lua") end)
m:separator()
m:add("settings", _("All settings"), function() ui.open("desktop", SETTINGS) end)

local function update(m)
  if unsaved then ui.set_brightness(unsaved) unsaved = nil end
  for _i, r in ipairs(refresh) do m:set_value(r[1], r[2]()) end
end
m.on_show = update
m.on_tick = update
m:show()
if unsaved then ui.set_brightness(unsaved) end
