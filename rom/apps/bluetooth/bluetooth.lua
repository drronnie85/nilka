-- @name    Bluetooth
-- @desc    Bluetooth audio and keyboard: search, connect, forget
-- @author  nilka
-- @icon    bluetooth
-- Системний застосунок (Параметри -> Зв'язок -> Bluetooth). Аудіо (колонка, навушники) — через міст на співпроцесорі (btaudio.*), клавіатура —
-- BLE самого ESP32-S3 (btkeyboard.*); є лише одне з них — одразу його сторінка. Керування — root (ui.require_admin).
-- Сторінка перебудовується, коли змінився status().revision.

nilka.need_gui() -- графічний: з оболонки — помилка

local function admin(fn, ...) ui.require_admin(fn, ...) end

local function page(title, source, build)
  local m = ui.Menu(title)
  local shown
  local function rebuild(m)
    local st = source.status()
    shown = st.revision
    local sel = m:selected()
    m:clear()
    local go = build(m, st)
    sel = go or sel -- build повернув, що показати
    if sel and sel <= m:count() then m:select(sel) end
  end
  rebuild(m)
  m.interval = 300
  m.on_tick = function(m)
    if source.status().revision ~= shown then rebuild(m) end
  end
  m:show()
end

-- ---------------------------------------------------------------- аудіо

local function audio_page()
  local st = btaudio.status()
  if btaudio.available and st.state == "idle" and not st.scanning then
    btaudio.scan() -- одразу шукаємо: найчастіше сюди заходять підключити новий пристрій
  end
  page(_("Audio"), btaudio, function(m, st)
    if not btaudio.available then
      m:add("warning", _("No BT bridge"))
      return
    end
    -- Стан поточного пристрою і явна дія: відключитись (звук — на динамік) / підключитись знову
    if st.peer == "" then
      m:add("bluetooth", _("No device"))
    else
      m:add(st.state == "streaming" and "volume" or "bluetooth", st.peer_name, _(st.state_name))
    end
    if st.state ~= "idle" then
      m:add("close", _("Disconnect"), function() admin(btaudio.disconnect) end)
    elseif st.peer ~= "" then
      m:add("play", _("Connect"), function() admin(btaudio.connect_last) end)
    end
    m:add("refresh", st.scanning and _("Scanning...") or _("Scan"), function() btaudio.scan() end)
    for _i, d in ipairs(btaudio.devices()) do
      m:add(d.addr == st.peer and "ok" or "audio", d.name ~= "" and d.name or d.addr, function()
        admin(btaudio.connect, d.addr, d.name)
      end)
    end
    if st.peer ~= "" then
      m:add("trash", _("Forget"), function()
        if ui.ask(_("Forget device?"), st.peer_name, false) then admin(btaudio.forget) end
      end)
    end
  end)
end

-- ---------------------------------------------------------------- BLE

-- Один стек NimBLE на все: зовнішня клавіатура, спостерігач і передавач (ble.*), nilka як клавіатура для комп'ютера.
-- Увімкнути й вимкнути — з перезапуском: стек бере пам'ять на старті
local KEYBOARD_STATE = {waiting = "Asleep", connecting = "Connecting", connected = "Connected"}

local function switch_ble()
  local on = not btkeyboard.enabled()
  admin(function()
    btkeyboard.set_enabled(on)
    if btkeyboard.status().state == "restart"
        and ui.ask(_("Restart now?"), _("BLE is switched on and off by a restart."), true) then
      sys.reboot()
    end
  end)
end

-- Зовнішня клавіатура: пошук, сполучення, забути
local function keyboard_page()
  local code -- показаний код сполучення
  page(_("Keyboard"), btkeyboard, function(m, st)
    local go
    if st.passkey then
      local i = m:add("edit", _("Type on it"), st.passkey .. " \u{F8A2}")
      if code ~= st.passkey then go = i end -- щойно з'явився — одразу на очі
    end
    code = st.passkey
    if st.addr ~= "" then
      m:add("keyboard", st.name, _(KEYBOARD_STATE[st.state] or "Asleep"))
      if st.battery then m:add("battery", _("Battery"), st.battery .. "%") end
    end
    if st.error then m:add("warning", _(st.error)) end
    m:add("refresh", st.state == "scanning" and _("Scanning...") or _("Scan"), function() admin(btkeyboard.scan) end)
    for _i, d in ipairs(btkeyboard.devices()) do
      if d.addr ~= st.addr or st.error then -- збережену — лише коли її треба сполучити наново
        m:add("plus", d.name ~= "" and d.name or d.addr, function() admin(btkeyboard.connect, d.addr) end)
      end
    end
    if st.addr ~= "" then
      m:add("trash", _("Forget"), function()
        if ui.ask(_("Forget keyboard?"), st.name, false) then admin(btkeyboard.forget) end
      end)
    end
    return go
  end)
end

local function ble_page()
  page("BLE", btkeyboard, function(m, st)
    m:add("power", "BLE", btkeyboard.enabled() and _("on") or _("off"), switch_ble)
    if st.state == "restart" then
      m:add("refresh", _("Restart"), function() admin(sys.reboot) end)
      return
    end
    if not btkeyboard.enabled() then return end
    local kbd = st.addr ~= "" and (st.passkey and _("Type on it") or _(KEYBOARD_STATE[st.state] or "Asleep")) or nil
    if st.error then kbd = _(st.error) end
    m:add("keyboard", _("Keyboard"), kbd, keyboard_page)
  end)
end

-- ----------------------------------------------------------------

if not btkeyboard.available or arg[1] == "audio" then
  audio_page()
elseif not btaudio.supported or arg[1] == "ble" then
  ble_page()
else
  local m = ui.Menu("Bluetooth")
  m:add("volume", _("Audio"), audio_page)
  m:add("bluetooth", "BLE", ble_page)
  m:show()
end
