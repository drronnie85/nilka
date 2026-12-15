-- @name    Servers
-- @desc    SSH, telnet, FTP and web server (OTA): on/off and address
-- @author  nilka
-- @icon    upload
-- Системний застосунок (Settings -> Network -> Servers). Вмикання — сервіси ОС (service.start/stop, потрібен root).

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

-- Стан англійською ("Off", "Client 1.2.3.4", "Updating 42%", адреса) -> мовою інтерфейсу
local function status_text(s)
  for _i, p in ipairs({"Clients: ", "Client ", "Updating "}) do
    if s:sub(1, #p) == p then return _(p) .. s:sub(#p + 1) end
  end
  return _(s)
end

local function toggle(id)
  local want = not enabled(id)
  local ok, done, err = ui.require_admin(function()
    if want then return service.start(id) end
    return service.stop(id)
  end)
  if ok and not done and err then ui.notify(err) end
end

-- Сторінка сервера: увімк./вимк. і стан (адреса / клієнт) — лише коли увімкнено; щосекунди оновлюється
local function page(s)
  local m = ui.Menu(s.title)
  local function refresh(m)
    local i = service.info(s.id)
    local on = i ~= nil and i.enabled
    m:set_value(1, onoff(on))
    if on and m:count() < 2 then
      m:add("wifi", "")
    elseif not on and m:count() >= 2 then
      m:remove(2)
    end
    if on then m:set(2, {text = status_text(i.status)}) end
  end
  m:add("power", s.title, "", function(m)
    toggle(s.id)
    refresh(m)
  end)
  refresh(m)
  m.on_show = refresh
  m.on_tick = refresh
  m:show()
end

local function main(only)
  for _i, s in ipairs(SERVERS) do
    if s.id == only then return page(s) end
  end
  local m = ui.Menu(_("Servers"))
  for _i, s in ipairs(SERVERS) do
    m:add(s.icon, s.title, onoff(enabled(s.id)), function() page(s) end)
  end
  m.on_show = function(m)
    for i, s in ipairs(SERVERS) do m:set_value(i, onoff(enabled(s.id))) end
  end
  m:show()
end

main(...) -- аргумент — одразу сторінка сервера: servers.lua ftp
