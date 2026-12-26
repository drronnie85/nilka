-- @name    Bluetooth
-- @desc    Bluetooth audio and keyboard: search, connect, forget
-- @author  nilka
-- @icon    bluetooth
-- Сторінки Параметрів (Екран і звук -> BT-аудіо; Пристрій -> Керування -> Клавіатура): "audio" — колонка, навушники через міст
-- на співпроцесорі (btaudio.*); "keyboard" — BLE-клавіатура самого ESP32-S3 (btkeyboard.*). Керування — root (ui.require_admin).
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
    -- Вимкнено — без таска й порту моста (~4,6 КБ внутрішньої RAM)
    m:add("power", _("BT audio"), btaudio.enabled and _("on") or _("off"), function()
      admin(function() btaudio.set_enabled(not btaudio.enabled) end)
    end)
    if not btaudio.enabled then return end
    if not btaudio.available then
      m:add("warning", _("No BT bridge"))
      m:add("refresh", _("Try again"), function() admin(btaudio.set_enabled, true) end)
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

local KEYBOARD_STATE = {waiting = "Asleep", connecting = "Connecting", connected = "Connected"}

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

-- ----------------------------------------------------------------

if arg[1] == "keyboard" or not btaudio.supported then keyboard_page() else audio_page() end
