-- @name    WiFi
-- @desc    Wireless networks: on/off, scan, connect, forget
-- @author  nilka
-- @icon    wifi
-- Системний застосунок (Параметри -> Зв'язок -> WiFi). Сканування — у фоні (wifi.scan_start / scan_result),
-- автопідключення не заважає, поки екран відкритий (wifi.hold). Підключення — сторінка зі станом;
-- керування — root (ui.require_admin). Довгий тап на мережі — деталі.

nilka.need_gui() -- графічний: з оболонки — помилка

local function admin(fn, ...)
  local ok, a, b = ui.require_admin(fn, ...)
  return ok, a, b
end

local function is_current(ssid)
  return wifi.state() == "connected" and wifi.ssid() == ssid
end

-- Сторінка підключення: стан оновлюється; вдалося — закривається сама, ні — причина (тап — назад)
local function connecting(ssid)
  local m = ui.Menu(ssid)
  local started, done_at, ok = sys.millis(), nil, false
  m:add("refresh", _("Connecting") .. "...", function() if done_at then return true end end)
  m.interval = 250
  m.on_tick = function(m)
    if done_at then
      if ok and sys.millis() - done_at > 1500 then m:close() end
      return
    end
    local st = wifi.state()
    if st == "connected" and wifi.ssid() == ssid then
      ok, done_at = true, sys.millis()
      m:set(1, {icon = "ok", text = _("Connected"), value = wifi.ip()})
    elseif st == "disconnected" or st == "off" then
      done_at = sys.millis()
      m:set(1, {icon = "close", text = _(wifi.last_error())})
    elseif sys.millis() - started > 20000 then
      admin(wifi.disconnect)
      done_at = sys.millis()
      m:set(1, {icon = "close", text = _("Timeout")})
    end
  end
  m:show()
end

-- Збережена / відкрита — одразу, інакше спершу пароль
local function connect(n)
  if n.saved or not n.secure then
    if admin(wifi.connect, n.ssid, nil, false) then connecting(n.ssid) end
    return
  end
  local pass = ui.input(_("Password: ") .. n.ssid, "", true)
  if pass and admin(wifi.connect, n.ssid, pass, false) then connecting(n.ssid) end
end

local function details(n)
  local m = ui.Menu(n.ssid)
  if is_current(n.ssid) then
    m:add("close", _("Disconnect"), function()
      admin(wifi.disconnect)
      return true
    end)
  else
    m:add("wifi", _("Connect"), function()
      m:close()
      connect(n)
    end)
  end
  if wifi.saved(n.ssid) then
    m:add("trash", _("Forget"), function()
      if ui.ask(_("Forget network?"), n.ssid, false) and admin(wifi.forget, n.ssid) then return true end
    end)
  end
  m:add("gps", n.rssi .. " dBm")
  m:add("settings", _("Channel %u", n.channel))
  m:add(n.secure and "eye_close" or "eye", n.security)
  if is_current(n.ssid) then m:add("home", wifi.ip()) end
  m:show()
end

local POWERS = {nil, 8.5, 11, 13, 15, 17, 19.5} -- дБм; перший — як у ядра
local function power_text()
  local p = wifi.txpower()
  return p and string.format("%.1f dBm", p) or _("default")
end
local function next_power()
  local cur = wifi.txpower()
  for i = 1, 7 do
    if POWERS[i] == cur then return POWERS[i % 7 + 1] end
  end
  return POWERS[2]
end

local FIRST = 4 -- перша мережа (після WiFi, Power, Scan)

local function main()
  local hold = wifi.hold() -- автопідключення не втручається в сканування
  local networks, scanning = {}, false
  local m = ui.Menu("WiFi")
  local build

  local function scan()
    if wifi.scan_start() then scanning = true end
  end

  local function icon_of(n)
    if is_current(n.ssid) then return "ok" end
    if wifi.saved(n.ssid) then return "save" end
    return n.secure and "wifi" or "eye"
  end

  local shown
  local function sig()
    return tostring(wifi.enabled()) .. wifi.state() .. wifi.ssid() .. tostring(scanning) .. power_text()
  end

  build = function(m)
    shown = sig()
    local sel = m:selected()
    local sel_ssid = sel and sel >= FIRST and networks[sel - FIRST + 1] and networks[sel - FIRST + 1].ssid
    m:clear()
    m:add("power", "WiFi", wifi.enabled() and _("on") or _("off"), function(m)
      local on = not wifi.enabled()
      if not admin(wifi.set_enabled, on) then return end
      networks, scanning = {}, false
      if on then scan() end
      build(m)
    end)
    m:add("charge", _("Power"), power_text(), function(m)
      local p = next_power()
      admin(wifi.set_txpower, p)
      m:set_value(2, power_text())
    end)
    if not wifi.enabled() then return end
    m:add("refresh", scanning and _("Scanning...") or _("Scan"), function(m)
      scan()
      build(m)
    end)
    for k, n in ipairs(networks) do
      local i = m:add(icon_of(n), n.ssid, function()
        if is_current(n.ssid) then details(n) else connect(n) end
      end)
      if n.ssid == sel_ssid then sel = i end
    end
    if sel and sel <= m:count() then m:select(sel) end
  end

  m.on_menu = function(m, i)
    local n = networks[i - FIRST + 1]
    if n then details(n) end
  end
  m.on_show = build
  m.interval = 300
  m.on_tick = function(m)
    if scanning then
      local r = wifi.scan_result()
      if r ~= nil then
        scanning = false
        if r then networks = r end
        return build(m)
      end
    end
    if sig() ~= shown then build(m) end
  end
  if wifi.enabled() then scan() end
  build(m)
  m:show()
  hold:release()
end

main()
