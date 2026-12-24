-- @name Notepad
-- @desc Кнопка «Notepad» для Windows: Win+R, notepad, Enter — по Bluetooth або USB
-- @icon keyboard
-- @permission ble "Натискати клавіші на комп'ютері по Bluetooth"
-- @permission pins "Натискати клавіші на комп'ютері по USB"
--
-- Розкладка на комп'ютері байдужа: літери йдуть кодами Alt+цифри (лише Windows, лише ASCII).

nilka.need_gui()

local COMMAND = "notepad"
local RUN_DELAY = 500 -- мс: поки відкриється вікно «Виконати»

state = state or {}
local via = state.via == "usb" and "usb" or "ble"

local function keyboard() return via == "usb" and usbkeyboard or blekeyboard end

-- Натиснути все по черзі; false — зв'язок обірвався
local function run(kb)
  if not kb.key("gui+r") then return false end
  sys.sleep(RUN_DELAY)
  if kb.type(COMMAND, "alt") ~= #COMMAND then return false end
  return kb.key("enter")
end

local function restart()
  ui.require_admin(sys.reboot)
end

-- Bluetooth: увімкнути рекламу; збережений комп'ютер підключиться сам. false — не вийшло (немає дозволу)
local function start_ble()
  if not blekeyboard.available or not ble.running() then return false end
  return blekeyboard.status().state ~= "off" or blekeyboard.start("nilka") == true
end

-- Чи готова клавіатура; якщо ні — зробити наступний крок або пояснити, чого бракує
local function prepare()
  local kb = keyboard()
  if not kb.available then
    ui.alert("Notepad", via == "usb" and "USB-клавіатура недоступна" or "Тут немає Bluetooth")
    return false
  end
  local st = kb.status().state
  if st == "ready" then return true end

  if via == "ble" then
    if not ble.running() then
      if ui.ask("Увімкнути Bluetooth?", "Потрібен перезапуск", true) then
        ui.require_admin(function()
          ble.set_enabled(true)
          sys.reboot()
        end)
      end
      return false
    end
    if start_ble() then
      ui.view_text("Підключіть ПК", "На комп'ютері: Параметри, Bluetooth, Додати пристрій, nilka.\n\n"
        .. "Якщо попросить код, він з'явиться тут у меню.")
    else
      ui.notify("Bluetooth не ввімкнувся", 3000, "error")
    end
    return false
  end

  if st == "off" then
    if not ui.ask("Стати USB-клавіатурою?", "COM-порт зникне до перезапуску", true) then return false end
    ui.require_admin(usbkeyboard.start)
  end
  for _i = 1, 25 do -- комп'ютер упізнає клавіатуру за секунду-дві
    st = usbkeyboard.status().state
    if st == "ready" then
      sys.sleep(500)
      return true
    end
    if st == "off" then return false end -- не дозволили
    if st == "suspended" then usbkeyboard.send() end -- розбудити комп'ютер
    sys.sleep(200)
  end
  ui.notify("Комп'ютер не відповідає", 3000, "error")
  return false
end

local STATES = {
  off = "вимкнено", advertising = "чекаю", connected = "сполучення", ready = "готово",
  waiting = "чекаю", suspended = "спить",
}

local m = ui.Menu("Клавіатура")
local shown, pairing

local function rebuild()
  local kb = keyboard()
  local st = kb.available and kb.status() or {state = "off"}
  local key = via .. st.state .. (st.passkey or "")
  if key == shown then return end
  shown = key
  local sel = not pairing and m:selected() or 1 -- код більше не потрібен — назад на кнопку
  m:clear()
  m:add("edit", "Notepad", function()
    if prepare() and not run(keyboard()) then ui.notify("Не надіслано", 3000, "error") end
  end)
  m:add(via == "usb" and "usb" or "bluetooth", via == "usb" and "USB" or "Bluetooth", STATES[st.state] or st.state,
    function()
      via = via == "usb" and "ble" or "usb"
      state.via = via -- збережеться при виході
      if via == "ble" then start_ble() end
      rebuild()
    end)
  pairing = st.passkey ~= nil
  if pairing then sel = m:add("keyboard", "Код для ПК", st.passkey) end -- набрати на комп'ютері
  if via == "usb" and st.state ~= "off" then
    m:add("refresh", "Повернути COM-порт", function()
      if ui.ask("Перезапустити?", "USB знову стане COM-портом", true) then restart() end
    end)
  end
  m:select(math.min(sel, m:count()))
end

if via == "ble" then start_ble() end
rebuild()
m.interval = 300
m.on_tick = rebuild
m:show()

-- Закрили — не лишати клавіатуру відкритою для всіх поруч
if blekeyboard.available and ble.running() then blekeyboard.stop() end
