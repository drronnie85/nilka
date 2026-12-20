-- @name    Settings
-- @desc    Connections, look, screen and sound, controls, apps, device
-- @author  nilka
-- @icon    settings
-- Усі налаштування ОС. Розділи — за наміром: Зв'язок, Вигляд, Екран і звук, Керування, Застосунки, Пристрій, Розробнику
-- (рідкісне: сервіси, розширення, журнал, скидання). Найчастіше — у швидкій панелі (rom/apps/quick, жест «налаштування»).
-- Окремі екрани — свої застосунки в /rom/apps, ui.launch. Системне — адміністратору (ui.require_admin: сеанс із sudo —
-- одразу, інакше пароль root). Корінь позначено (m.settings): жест «налаштування» повертає до нього.
-- Аргумент "language" / "theme" — одразу Пристрій -> Мова / Вигляд -> Тема (після зміни екрани перебудовуються, скрипт — заново).

nilka.need_gui() -- графічний: з оболонки — помилка

local info = sys.info()

local function app(name, ...)
  local args = {...}
  return function() ui.launch("/rom/apps/" .. name .. "/" .. name .. ".lua", table.unpack(args)) end
end

-- Пункт для адміністратора: fn виконується від root (не той пароль / скасували — нічого)
local function admin(fn)
  return function(...) ui.require_admin(fn, ...) end
end

local function size_text(n)
  if n >= 1024 * 1024 * 1024 then return string.format("%.1f GB", n / (1024 * 1024 * 1024)) end
  if n >= 1024 * 1024 then return string.format("%.1f MB", n / (1024 * 1024)) end
  return string.format("%d KB", n // 1024)
end

local function onoff(b) return b and _("on") or _("off") end

-- ---------------------------------------------------------------- зв'язок

local function wifi_value()
  if not wifi.enabled() then return _("off") end
  if info.round then return _("on") end -- назва мережі на круглому не влазить
  return wifi.state() == "connected" and wifi.ssid() or _("on")
end

local function connections_menu()
  local m = ui.Menu(_("Connections"))
  local w = m:add("wifi", "WiFi", wifi_value(), app("wifi"))
  if btaudio.available or btkeyboard.available then m:add("bluetooth", "Bluetooth", app("bluetooth")) end
  m:add("upload", _("Servers"), app("servers"))
  m.on_show = function(m) m:set_value(w, wifi_value()) end
  m:show()
end

-- ---------------------------------------------------------------- вигляд

-- Тема: кольори інтерфейсу + її шпалери (system/theme.h). Вбудовані — Темна / Світла, решта — пакети (themes/).
-- Вибір перебудовує екрани; налаштування відкриваються знову на сторінці «Вигляд»
local function theme_name()
  for _i, t in ipairs(ui.themes()) do
    if t.id == ui.theme() then return t.name end
  end
  return ui.theme()
end

-- Чи є в репозиторіях невстановлені пакети типу kind (або списків ще немає: невідомо)
local function repo_has(kind)
  local f = io.popen("pkg avail 2>/dev/null")
  local known, left = false, false
  for line in (f:read("a") or ""):gmatch("[^\r\n]+") do -- name version title desc installed missing kind
    local c = {}
    for v in (line .. "\t"):gmatch("([^\t]*)\t") do c[#c + 1] = v end
    if c[7] then
      known = true
      if c[7] == kind and c[5] == "" then left = true end
    end
  end
  f:close()
  return left or not known
end

local function theme_menu()
  local m = ui.Menu(_("Theme"))
  local more = false
  local function build(m)
    m:clear()
    local cur, at = ui.theme(), nil
    for _i, t in ipairs(ui.themes()) do
      local i = m:add(t.preview ~= "" and t.preview or "tint", t.name, t.id == cur and "\u{F00C}" or nil, function(m, i)
        if t.id ~= ui.theme() then
          if at then m:set_value(at, nil) end
          m:set_value(i, "\u{F00C}") -- видно одразу: екрани перебудуються, скрипт — заново (повернеться сюди)
          ui.set_theme(t.id, "theme")
        end
        return true
      end)
      if t.id == cur then at = i end
    end
    if more then
      m:separator()
      m:add("download", _("More themes"), function()
        ui.launch("/rom/apps/packages/packages.lua", "themes")
      end)
    end
    return at
  end
  -- «Ще теми» — лише коли в репозиторіях є невстановлені (або списків ще немає: невідомо). Перевірка — після показу
  local function check(m)
    m.on_tick = nil
    if more ~= repo_has("theme") then
      more = not more
      local sel = m:selected()
      build(m)
      if sel and sel <= m:count() then m:select(sel) end
    end
  end
  local at = build(m)
  if at then m:select(at) end
  m.interval = 100
  m.on_tick = check
  m.on_show = function(m) -- з «Ще теми» могли поставити нову
    build(m)
    m.on_tick = check
  end
  m:show()
end

local function look_menu(open_theme)
  local m = ui.Menu(_("Look"))
  local th = m:add("tint", _("Theme"), theme_name(), theme_menu)
  m:add("image", _("Wallpaper"), app("wallpaper"))
  m:add("list", _("Status bar"), app("statusbar"))
  m:add("eye_close", _("Screensaver"), app("screensaver"))
  m.on_show = function(m) -- повернулись з «Ще теми» / вибору
    m:set_value(th, theme_name())
    if open_theme then
      open_theme = nil
      theme_menu()
    end
  end
  m:show()
end

-- ---------------------------------------------------------------- екран і звук

local function screen_menu()
  local m = ui.Menu(_("Screen & sound"))
  local unsaved -- яскравість змінюється наживо, а зберігається раз на секунду / при виході (не на кожен клац)
  if ui.brightness() then
    m:slider("eye", _("Brightness"), {min = 5, max = 100, step = 5, value = ui.brightness(), unit = "%"},
      function(m, i, v)
        ui.set_brightness(v, false)
        unsaved = v
      end)
    m.interval = 1000
    m.on_tick = function()
      if unsaved then ui.set_brightness(unsaved) unsaved = nil end
    end
  end
  local function off_text(v) return v == 0 and _("never") or _("%d min", v) end
  m:add("power", _("Screen off"), off_text(screensaver.get().off), function(m, i)
    local s = ui.Menu(_("Screen off"))
    local cur = screensaver.get().off
    for _i, v in ipairs({0, 1, 2, 5, 10, 15, 30, 60}) do
      local k = s:add(v == cur and "ok" or nil, off_text(v), function()
        screensaver.set{off = v}
        m:set_value(i, off_text(v))
        return true
      end)
      if v == cur then s:select(k) end
    end
    s:show()
  end)
  if audio.available or buzzer.available or mic.available then
    local function volume() return audio.available and (feedback.volume() .. "%") or nil end
    local snd = m:add("volume", _("Sound"), volume(), app("sound"))
    m.on_show = function(m) m:set_value(snd, volume()) end
  end
  m:show()
  if unsaved then ui.set_brightness(unsaved) end
end

-- ---------------------------------------------------------------- користувачі

local function is_admin(name)
  return name == "root" or users.can_sudo(name)
end

-- Новий пароль: root міняє будь-кому; сам собі — зі старим
local function change_password(name)
  local old
  if not users.is_root() then
    old = ui.input(_("Old password"), "", true)
    if not old then return end
  end
  local p = ui.input(name .. ": " .. _("Password"), "", true)
  if not p or p == "" then return end
  local ok, err = users.set_password(name, p, old)
  ui.notify(ok and _("Password changed") or err)
end

local function user_page(name)
  local m = ui.Menu(name)
  local function build(m)
    m:clear()
    local u = users.find(name)
    if not u then return m:close() end
    m:add("list", _("Groups"), table.concat(users.groups_of(name), ", "))
    m:add("home", _("Folder"), u.home)
    m:add("eye_close", _("Password"), function() change_password(name) end)
    m:add(ui.user_icon(name), _("Icon"), function() ui.open("icon", name) end)
    m:add("power", _("Active"), users.enabled(name) and _("on") or _("off"), function(m)
      local ok, err = users.set_enabled(name, not users.enabled(name))
      if not ok then ui.notify(err) end
      build(m)
    end)
    if name ~= "root" then
      local sudo = users.can_sudo(name)
      m:add("settings", "sudo", sudo and _("on") or _("off"), function(m)
        local ok, err = (sudo and users.remove_from_group or users.add_to_group)(name, "sudo")
        if not ok then ui.notify(err) end
        build(m)
      end)
      m:add("trash", _("Delete"), function()
        if not ui.ask(_("Remove user?"), name, false) then return end
        local ok, err = users.remove(name)
        if not ok then ui.notify(err) end
        return ok
      end)
    end
  end
  build(m)
  m.on_show = build -- іконку могли змінити
  m:show()
end

local function auto_login_menu()
  local m = ui.Menu(_("Auto login"))
  local cur = users.auto_login()
  m:add(cur == "" and "ok" or "eye_close", _("Off"), function()
    users.set_auto_login("")
    return true
  end)
  for _i, u in ipairs(users.list()) do
    if users.enabled(u.name) then
      local i = m:add(u.name == cur and "ok" or ui.user_icon(u.name), u.name, function()
        users.set_auto_login(u.name)
        return true
      end)
      if u.name == cur then m:select(i) end
    end
  end
  m:show()
end

local function users_menu()
  local m = ui.Menu(_("Users"))
  local function build(m)
    local sel = m:selected()
    m:clear()
    local me = users.session() or users.current()
    m:add("shuffle", _("Switch user"), function() ui.open("switch_user") end) -- поверх; передумав — назад
    m:add("power", _("Log out"), me, function() ui.open("logout") end)
    if not is_admin(me) then
      m:add("eye_close", _("Password"), function() change_password(me) end)
      m:add(ui.user_icon(me), _("Icon"), function() ui.open("icon", me) end)
    end
    local auto = users.auto_login()
    m:add("loop", _("Auto login"), auto == "" and _("off") or auto, admin(auto_login_menu))
    for _i, u in ipairs(users.list()) do
      m:add(ui.user_icon(u.name), u.name, admin(function() user_page(u.name) end))
    end
    m:add("plus", _("Add user"), admin(function()
      local n = ui.input(_("User name"), "", "plain")
      if not n or n == "" then return end
      local ok, err = users.add(n)
      if not ok then return ui.notify(err) end
      change_password(n) -- без пароля вхід заблоковано
    end))
    if sel and sel <= m:count() then m:select(sel) end
  end
  build(m)
  m.on_show = build
  m:show()
end

-- ---------------------------------------------------------------- пристрій

local function language_menu()
  local m = ui.Menu(_("Language"))
  local cur, at = ui.language(), nil
  for _i, l in ipairs(ui.languages()) do
    local i = m:add(l.code == cur and "ok" or nil, l.name, function(m, i)
      if l.code ~= cur then
        if at then m:set(at, {icon = ""}) end
        m:set(i, {icon = "ok"}) -- видно одразу: екрани перебудуються, скрипт — заново (повернеться сюди)
        ui.set_language(l.code, "language")
      end
      return true
    end)
    if l.code == cur then
      at = i
      m:select(i)
    end
  end
  m:show()
end

-- Розкладки екранної клавіатури (system/keyboard.h): тап — увімкнути / вимкнути. Нові — пакети (keyboards/)
local function keyboard_menu()
  local m = ui.Menu(_("Keyboard"))
  local more = false
  local function build(m)
    local sel = m:selected()
    m:clear()
    for _i, k in ipairs(keyboard.layouts()) do
      m:add("keyboard", k.name, _(k.enabled and "on" or "off"), function(m)
        if keyboard.set_enabled(k.id, not k.enabled) then
          build(m)
        else
          ui.notify(_("At least one layout is needed"))
        end
      end)
    end
    if more then
      m:separator()
      m:add("download", _("More layouts"), function()
        ui.launch("/rom/apps/packages/packages.lua", "keyboards")
      end)
    end
    if sel and sel <= m:count() then m:select(sel) end
  end
  m.interval = 100
  local function check(m) -- після показу: pkg читає списки репозиторіїв
    m.on_tick = nil
    if more ~= repo_has("keyboard") then
      more = not more
      build(m)
    end
  end
  m.on_show = function(m)
    build(m)
    m.on_tick = check
  end
  build(m)
  m:show()
end

local function time_known() return os.time() > 1700000000 end
local function time_value(fmt) return time_known() and os.date(fmt) or _("unknown") end
local function zone_name()
  local tz, name = time.zone()
  return name and _(name) or tz
end

local function zone_menu()
  local m = ui.Menu(_("Time zone"))
  local cur = time.zone()
  for _i, z in ipairs(time.zones()) do
    local i = m:add(z.tz == cur and "ok" or nil, _(z.name), function()
      time.set_zone(z.name)
      return true
    end)
    if z.tz == cur then m:select(i) end
  end
  m:show()
end

local function datetime_menu()
  local m = ui.Menu(_("Date & time"))
  local function refresh(m)
    m:set_value(1, time_value("%H:%M"))
    m:set_value(2, time_value("%d.%m.%Y"))
    m:set_value(3, zone_name())
  end
  m:add("bell", _("Time"), "")
  m:add("list", _("Date"), "")
  m:add("gps", _("Zone"), "", zone_menu)
  m:add("refresh", _("Sync"), function(m) -- SNTP: до 5 с
    if wifi.state() ~= "connected" then return ui.notify(_("No network")) end
    ui.notify(_("Syncing…"), 1500)
    local off = time.sync("pool.ntp.org", 5)
    ui.notify(off and _("Time synced (%+.1f s)", off) or _("Sync failed"), 2500)
    refresh(m)
  end)
  refresh(m)
  m.on_show = refresh
  m.on_tick = refresh
  m.interval = 5000
  m:show()
end

-- <ім'я>.local у мережі й запрошення оболонки (за замовчуванням — з MAC)
local function edit_name(m, i)
  local v = ui.input(_("Device name"), wifi.hostname(), "plain")
  if not v then return end
  local h = v:lower():gsub("[^a-z0-9%-]", ""):gsub("^%-+", ""):gsub("%-+$", ""):sub(1, 32)
  if not wifi.set_hostname(h == wifi.default_hostname() and "" or h) then ui.notify(_("Invalid name")) end
  m:set_value(i, wifi.hostname())
end

local function storage_menu()
  local m = ui.Menu(_("Storage"))
  for _i, v in ipairs({{"/sd", "SD"}, {"/flash", "Flash"}}) do
    local inf = fs.info(v[1])
    m:add("drive", v[2], inf and size_text(inf.free) or "\u{2014}", function() ui.open("volume", v[1]) end)
  end
  -- Домашня папка (/home): на /sd чи /flash; вміст не переноситься
  m:add("home", _("Folder"), fs.home(), function(m, i)
    local p = ui.pick_folder(_("Home folder"), fs.home())
    if not p then return end
    if not fs.set_home(p) then ui.notify(_("Only on /sd or /flash")) end
    m:set_value(i, fs.home())
  end)
  m:show()
end

-- Журнал (dmesg): знімок у /tmp і перегляд
local function open_log()
  local p = "/tmp/dmesg.txt"
  local f = io.open(p, "wb")
  if not f then return ui.notify(_("Can't open")) end
  f:write(sys.syslog())
  f:close()
  ui.open("text", p)
end

local CRASH_LOG = "/var/log/crash.log"

local function reset_menu()
  local m = ui.Menu(_("Factory reset"))
  for _i, keep in ipairs({true, false}) do
    m:add(keep and "wifi" or "trash", keep and _("Keep WiFi") or _("Reset all"), function()
      if ui.ask(_("Reset settings and reboot?"), _("Apps, users and all files in /home will be removed"), false) then
        if not sys.factory_reset(keep) then ui.notify(_("Busy")) end -- скрипт сам перезавантажить
      end
    end)
  end
  if fs.info("/sd") then -- лише форматування картки, без скидання (та сама mkfs, що й Files -> sd/ -> Format)
    m:separator()
    m:add("sd", _("Format SD"), function()
      if ui.ask(_("Format the SD card?"), _("Everything on the SD card will be erased"), false) then
        ui.notify(os.execute("mkfs /sd > /dev/null") and _("SD card formatted") or _("Format failed"))
      end
    end)
  end
  m:show()
end

-- Резервна копія (команда backup): створити / відновити з вибраного архіву (скидання + архів + перезапуск)
local function backup_menu()
  local m = ui.Menu(_("Backup"))
  local function quote(s) return "'" .. s:gsub("'", "'\\''") .. "'" end
  m:add("save", _("Create backup"), function()
    ui.notify(_("Creating backup..."), 60000)
    local ok = os.execute("backup -q")
    ui.notify(ok and _("Backup created") or _("Backup failed"))
  end)
  m:add("download", _("Restore"), function()
    local dir = fs.is_dir("/sd/backup") and "/sd/backup" or (fs.is_dir("/flash/backup") and "/flash/backup" or nil)
    local p = ui.pick_file(_("Restore"), dir, {"zip"})
    if not p then return end
    if ui.ask(_("Restore from backup?"), _("Apps, users and all files in /home will be replaced. The device will reboot"), false) then
      ui.notify(_("Restoring..."), 600000)
      if not os.execute("restore -y -r " .. quote(p)) then ui.notify(_("Restore failed")) end
    end
  end)
  m:show()
end

local function storage_value()
  local inf = fs.info("/sd") or fs.info("/flash")
  return inf and size_text(inf.free) or ""
end

local function controls_menu()
  local m = ui.Menu(_("Controls"))
  m:add("refresh", _("Rotation"), (ui.rotation() * 90) .. "\u{B0}", function(m, i) -- тап — наступні 90°
    local r = (ui.rotation() + 1) % 4
    ui.set_rotation(r) -- застосується в LVGL-таску
    m:set_value(i, (r * 90) .. "\u{B0}")
  end)
  if sys.has("encoder") then
    m:add("loop", _("Knob gestures"), onoff(ui.spin_gestures()), function(m, i)
      ui.set_spin_gestures(not ui.spin_gestures())
      m:set_value(i, onoff(ui.spin_gestures()))
    end)
  end
  if vibro.available then
    m:add("bell", _("Vibration"), onoff(feedback.vibro()), function(m, i)
      feedback.set_vibro(not feedback.vibro())
      if feedback.vibro() then vibro.play("click") end -- увімкнули — один раз; вимкнули — тиша
      m:set_value(i, onoff(feedback.vibro()))
    end)
  end
  m:add("keyboard", _("Keyboard"), keyboard_menu)
  m:show()
end

local function device_menu(open_language)
  local m = ui.Menu(_("Device"))
  local short = {}
  for _i, l in ipairs(ui.languages()) do short[l.code] = l.short end
  m:add("list", _("Language"), short[ui.language()], function() language_menu() end)
  m:add("bell", _("Date & time"), admin(datetime_menu))
  m:add("eye_close", _("Users"), users_menu)
  m:add("edit", _("Name"), wifi.hostname(), admin(edit_name))
  m:add("sd", _("Storage"), storage_value(), admin(storage_menu))
  if ui.can_open("usbdrive") then m:add("usb", _("USB drive"), admin(function() ui.open("usbdrive") end)) end
  m:add("save", _("Backup"), admin(backup_menu))
  m:add("list", _("About"), app("about"))
  if open_language then
    m.on_show = function(m)
      m.on_show = nil
      language_menu()
    end
  end
  m:show()
end

local function developer_menu()
  local m = ui.Menu(_("Developer"))
  m:add("play", _("Services"), admin(app("services")))
  m:add("shuffle", _("Extension"), app("extension"))
  m:add("list", _("Log"), open_log)
  if fs.exists(CRASH_LOG) then m:add("warning", _("Crash report"), function() ui.open("text", CRASH_LOG) end) end
  m:add("trash", _("Factory reset"), admin(reset_menu))
  m:show()
end

-- ---------------------------------------------------------------- корінь

local function main(arg)
  local m = ui.Menu(_("Settings"))
  m.settings = true
  local net = m:add("wifi", _("Connections"), connections_menu)
  local look = m:add("tint", _("Look"), function() look_menu() end)
  m:add("eye", _("Screen & sound"), screen_menu)
  m:add("refresh", _("Controls"), controls_menu)
  m:add("drive", _("Apps"), admin(app("packages")))
  local dev = m:add("home", _("Device"), function() device_menu() end)
  m:add("edit", _("Developer"), developer_menu)
  m:select(arg == "language" and dev or arg == "theme" and look or net) -- «назад» — на тому ж пункті
  local first = true
  m.on_show = function()
    if not first then return end
    first = false
    if arg == "language" then device_menu(true) end
    if arg == "theme" then look_menu(true) end
  end
  m:show()
end

main(...)
