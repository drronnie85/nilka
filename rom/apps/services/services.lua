-- @name    Services
-- @desc    Scheduler, log and Lua services: state, start, stop, autostart
-- @author  nilka
-- @icon    play
-- Системний застосунок (Параметри -> Застосунки -> Сервіси). Вбудовані, яких немає деінде (cron, syslogd), —
-- увімк./вимк.; Lua-сервіси (/etc/services.d) — запуск, зупинка, автозапуск, політика перезапуску, налаштування скрипта,
-- прибрати. WiFi і сервери (ssh telnet ftp web) — у Параметри -> Зв'язок (тут не дублюються); з оболонки `service` — усі.
-- Керування — root (ui.require_admin). Екрани оновлюються, коли змінився стан.

nilka.need_gui() -- графічний: з оболонки — помилка

local function onoff(b) return b and _("on") or _("off") end

-- Мають свої екрани в Параметри -> Зв'язок
local ELSEWHERE = {wifi = true, ssh = true, telnet = true, ftp = true, web = true}

local function state_text(i)
  if i.builtin then return onoff(i.enabled) end
  return _(i.state) -- running, stopped, restarting, stopping, finished, failed
end

local function icon_of(i)
  if i.builtin then return "settings" end
  if i.state == "running" then return "play" end
  if i.state == "failed" then return "warning" end
  if i.state == "restarting" or i.state == "stopping" then return "refresh" end
  return "stop"
end

-- Дія від root; помилка — повідомленням
local function admin(fn, ...)
  local ok, res, err = ui.require_admin(fn, ...)
  if ok and not res and err then ui.notify(err) end
  return ok and res
end

local function page(name)
  local m = ui.Menu(name)
  local shown

  local function sig()
    local i = service.info(name)
    if not i then return "-" end
    return table.concat({i.status, tostring(i.enabled), i.state, i.restart or "", tostring(i.restarts or 0)}, "|")
  end

  local function build(m)
    shown = sig()
    local sel = m:selected()
    m:clear()
    local i = service.info(name)
    if not i then
      m:add("warning", _("Not found"))
      return
    end
    if i.desc ~= "" and i.desc ~= i.script then m:add("list", i.desc) end -- без @desc опис — шлях скрипта
    if i.builtin or i.status ~= i.state then m:add(icon_of(i), i.status) end
    if i.builtin then
      if i.can_stop then
        m:add("power", _("Enabled"), onoff(i.enabled), function()
          admin(i.enabled and service.disable or service.enable, name)
        end)
      end
    else
      local run = i.running
      m:add(run and "stop" or "play", run and _("Stop") or _("Start"), state_text(i), function()
        admin(run and service.stop or service.start, name)
      end)
      m:add("refresh", _("Restart now"), function()
        ui.notify(_("Restarting..."), 1500)
        admin(service.restart, name)
      end)
      -- «Boot» — лише автозапуск (як `service NAME enable`), без запуску/зупинки зараз
      m:add("home", _("Boot"), onoff(i.enabled), function()
        admin(i.enabled and service.disable or service.enable, name)
      end)
      local NEXT = {no = "on-failure", ["on-failure"] = "always", always = "no"}
      m:add("loop", _("Restart"), _(i.restart), function()
        admin(service.set_restart, name, NEXT[i.restart] or "no")
      end)
      local man = sys.manifest(i.script)
      if man and man.config > 0 then
        m:add("settings", _("Settings"), function() ui.config(i.script) end)
      end
      m:add("file", i.script)
      m:add("trash", _("Remove"), function()
        if ui.ask(_("Remove service?"), name, false) and admin(service.remove, name) then return true end
      end)
    end
    if sel and sel <= m:count() then m:select(sel) end
  end

  build(m)
  m.interval = 500
  m.on_tick = function(m)
    if not service.info(name) then return m:close() end
    if sig() ~= shown then build(m) end
  end
  m:show()
end

local function list_sig()
  local t = {}
  for _i, i in ipairs(service.all()) do
    if not ELSEWHERE[i.name] then t[#t + 1] = i.name .. tostring(i.enabled) .. i.state end
  end
  return table.concat(t, "|")
end

local function main()
  local m = ui.Menu(_("Services"))
  local shown
  local function build(m)
    shown = list_sig()
    local sel = m:selected()
    m:clear()
    for _i, i in ipairs(service.all()) do
      if not ELSEWHERE[i.name] then m:add(icon_of(i), i.name, state_text(i), function() page(i.name) end) end
    end
    m:add("plus", _("Add"), function()
      local p = ui.pick_file(_("Script"), nil, {"lua"})
      if not p then return end
      -- Від root — лише скрипти з системних папок; інший (/flash/lua, /sd, домашня) — від імені того, хто на екрані
      local ok, n, err = ui.require_admin(service.add, p)
      if ok and not n and err and err:find("not a system path", 1, true) then
        local who = users.session() or "nilka"
        if who == "root" then who = "nilka" end
        ok, n, err = ui.require_admin(service.add, p, nil, {user = who})
      end
      if ok then ui.notify(n and (_("Service added") .. ": " .. n) or err) end
      build(m)
    end)
    if sel and sel <= m:count() then m:select(sel) end
  end
  build(m)
  m.interval = 500
  m.on_tick = function(m)
    if list_sig() ~= shown then build(m) end
  end
  m:show()
end

main()
