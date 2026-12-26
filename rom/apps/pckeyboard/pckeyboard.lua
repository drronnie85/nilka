-- @name    Keyboard for PC
-- @desc    Types text and presses keys on a computer, over Bluetooth or USB
-- @author  nilka
-- @icon    keyboard
-- nilka як клавіатура для комп'ютера, телефона чи телевізора: blekeyboard (BLE) або usbkeyboard (кабель). Запускається з
-- Параметрів (Зв'язок) і теки Програми. BLE діє, поки екран відкритий: сполучитись може будь-хто поруч.

nilka.need_gui() -- графічний: з оболонки — помилка

state = state or {}

local STATES = {
  off = "off", advertising = "Waiting", connected = "Pairing", ready = "Ready", waiting = "Waiting", suspended = "Asleep",
}

local function ble_ok() return blekeyboard.available and ble.running() end
local function status(kb) return kb.available and kb.status() or {state = "off"} end

-- Чим друкуємо: кабель, якщо комп'ютер його вже прийняв, інакше Bluetooth; nil — ніхто не підключений
local function active()
  if status(usbkeyboard).state == "ready" then return usbkeyboard end
  if ble_ok() and status(blekeyboard).state == "ready" then return blekeyboard end
end

-- Надіслати; відповідь самої функції або nil з повідомленням, якщо зв'язок обірвався
local function send(what, ...)
  local kb = active()
  local r, missed
  if kb then r, missed = kb[what](...) end
  if not r then ui.notify(_("Not connected"), 3000, "error") return end
  return r, missed
end

-- ---------------------------------------------------------------- друк

-- Розкладка, увімкнена на комп'ютері: від неї залежить, яка клавіша дає літеру
local function layouts()
  local r = {}
  for _i, k in ipairs(keyboard.layouts()) do r[#r + 1] = {id = k.id, name = k.name} end
  r[#r + 1] = {id = "alt", name = _("Any (Windows)")} -- коди Alt+цифри: лише латиниця
  return r
end

local function layout_name()
  for _i, l in ipairs(layouts()) do
    if l.id == (state.layout or "en") then return l.name end
  end
  return state.layout
end

local function type_text()
  local text = ui.input(_("Text"), "", "plain")
  if not text or text == "" then return end
  local typed, missed = send("type", text, state.layout or "en")
  if typed and missed > 0 then ui.notify(_("Not in this layout: ") .. missed, 4000, "error") end
end

-- Меню кнопок: {іконка, назва, що натиснути [, модифікатори]}; натиснули — лишаємось тут
local function buttons(title, what, list)
  local m = ui.Menu(title)
  for _i, b in ipairs(list) do
    m:add(b[1], b[2], function() send(what, b[3], b[4]) end)
  end
  m:show()
end

local WIN = 8 -- сама клавіша Win: модифікатор без коду

local function keys_menu()
  buttons(_("Keys"), "key", {
    {"ok", "Enter", "enter"}, {"close", "Esc", "esc"}, {"left", "Backspace", "backspace"}, {"keyboard", "Tab", "tab"},
    {"keyboard", _("Space"), "space"}, {"up", _("Up"), "up"}, {"down", _("Down"), "down"}, {"left", _("Left"), "left"},
    {"right", _("Right"), "right"}, {"keyboard", "Page Up", "pageup"}, {"keyboard", "Page Down", "pagedown"},
    {"copy", "Ctrl+C", "ctrl+c"}, {"paste", "Ctrl+V", "ctrl+v"}, {"keyboard", "Ctrl+Z", "ctrl+z"},
    {"keyboard", "Alt+Tab", "alt+tab"}, {"home", "Win", 0, WIN}, {"keyboard", "Win+L", "gui+l"},
    {"keyboard", "Print Screen", "printscreen"},
  })
end

local function media_menu()
  buttons(_("Media"), "media", {
    {"play", _("Play / pause"), "play_pause"}, {"volume", _("Louder"), "volume_up"}, {"volume", _("Quieter"), "volume_down"},
    {"mute", _("Mute"), "mute"}, {"next", _("Next"), "next"}, {"prev", _("Previous"), "prev"},
  })
end

-- ---------------------------------------------------------------- зв'язок

local function toggle_ble()
  if not ble_ok() then -- стек BLE бере пам'ять на старті
    if ui.ask(_("Turn on Bluetooth?"), _("This needs a restart."), true) then
      ui.require_admin(function()
        ble.set_enabled(true)
        sys.reboot()
      end)
    end
  elseif status(blekeyboard).state ~= "off" then
    blekeyboard.stop()
    state.ble = nil
  elseif blekeyboard.start() then
    state.ble = true -- наступного разу — одразу: збережений комп'ютер підключиться сам
    ui.notify(_("On the computer: add a Bluetooth device, nilka"), 6000)
  else
    ui.notify(_("Bluetooth did not start"), 3000, "error")
  end
end

local function toggle_usb()
  if status(usbkeyboard).state == "off" then
    if ui.ask(_("Become a USB keyboard?"), _("The COM port is gone until a restart."), true) then
      ui.require_admin(usbkeyboard.start)
    end
  elseif ui.ask(_("Restart now?"), _("USB becomes a COM port again."), true) then
    ui.require_admin(usbkeyboard.stop)
  end
end

-- ---------------------------------------------------------------- екран

local m = ui.Menu(_("Keyboard for PC"))
local shown, was_ready

local function rebuild()
  local b, u = ble_ok() and status(blekeyboard) or {state = "off"}, status(usbkeyboard)
  local ready = active() ~= nil
  local key = table.concat({b.state, b.passkey or "", u.state, layout_name() or ""}, "|")
  if key == shown then return end
  shown = key
  local sel = m:selected()
  m:clear()
  if b.passkey then sel = m:add("edit", _("PC code"), b.passkey) end -- код — одразу на очі
  if ready then
    m:add("edit", _("Type text"), type_text)
    m:add("keyboard", _("Keys"), keys_menu)
    m:add("volume", _("Media"), media_menu)
    m:add("list", _("PC layout"), layout_name(), function()
      local list, names = layouts(), {}
      for i, l in ipairs(list) do names[i] = l.name end
      local i = ui.menu(_("PC layout"), names)
      if i then state.layout = list[i].id end
      rebuild()
    end)
    m:separator()
  end
  if blekeyboard.available then
    m:add("bluetooth", "Bluetooth", _(STATES[b.state] or b.state), function() toggle_ble() rebuild() end)
  end
  if usbkeyboard.available or u.state ~= "off" then
    m:add("usb", "USB", _(STATES[u.state] or u.state), function() toggle_usb() rebuild() end)
  end
  if ble_ok() then
    m:add("trash", _("Forget computers"), function()
      if ui.ask(_("Forget computers?"), _("They will have to be paired again."), false) then blekeyboard.forget() end
    end)
  end
  if ready ~= was_ready and not b.passkey then sel = 1 end -- підключились — одразу «Друкувати»
  was_ready = ready
  if sel then m:select(math.max(1, math.min(sel, m:count()))) end
end

if state.ble and ble_ok() then blekeyboard.start() end
rebuild()
m.interval = 300
m.on_tick = rebuild
m:show()

if ble_ok() then blekeyboard.stop() end
