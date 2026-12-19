-- @name    Servers
-- @desc    SSH, telnet, FTP and web server (OTA): on/off and address
-- @author  nilka
-- @icon    upload
-- Системний застосунок (Параметри -> Зв'язок -> Сервери). Тап по серверу вмикає / вимикає його (service.start/stop,
-- потрібен root); під рискою — адреса пристрою, спільна для всіх: IP та ім'я mDNS. Стан кожного — Сервіси.

nilka.need_gui() -- графічний: з оболонки — помилка

local SERVERS = {
  {id = "ssh", title = "SSH", icon = "keyboard"},
  {id = "telnet", title = "Telnet", icon = "keyboard"},
  {id = "ftp", title = "FTP", icon = "drive"},
  {id = "web", title = "Web (OTA)", icon = "upload"},
}

local function enabled(id)
  local i = service.info(id)
  return i ~= nil and i.enabled
end

local function onoff(b)
  return b and _("on") or _("off")
end

local function toggle(id)
  local want = not enabled(id)
  local ok, done, err = ui.require_admin(function()
    if want then return service.start(id) end
    return service.stop(id)
  end)
  if ok and not done and err then ui.notify(err) end
end

-- Рядки адреси: {icon, text, value}
local function address()
  local ip = wifi.state() == "connected" and wifi.ip() or ""
  if ip == "" then return {{"wifi", _("Waiting for WiFi")}} end
  return {{"", "IP", ip}, {"", "mDNS", wifi.hostname() .. ".local"}}
end

local m = ui.Menu(_("Servers"))
for i, s in ipairs(SERVERS) do
  m:add(s.icon, s.title, "", function(m)
    toggle(s.id)
    m:set_value(i, onoff(enabled(s.id)))
  end)
end
m:separator()

local function refresh(m)
  for i, s in ipairs(SERVERS) do m:set_value(i, onoff(enabled(s.id))) end
  local rows, first = address(), #SERVERS + 2
  for k, r in ipairs(rows) do
    local i = first + k - 1
    if i > m:count() then
      m:add(r[1], r[2], r[3])
    else
      m:set(i, {icon = r[1], text = r[2], value = r[3] or ""})
    end
  end
  while m:count() >= first + #rows do m:remove(m:count()) end
end

refresh(m)
m.on_show = refresh
m.on_tick = refresh -- раз на секунду: WiFi міг з'явитись / зникнути, сервер — увімкнутись з оболонки
m:show()
