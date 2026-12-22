-- Помічники для пунктів Параметрів (rom/share/settings: рядки-desklet): require "setting" — глобальні
--   app(name, ...)  — open: запустити /rom/apps/NAME/NAME.lua з аргументами
--   admin(fn)       — fn від root (ui.require_admin; не той пароль / скасували — нічого)
--   onoff(b)        — «увімк» / «вимк»
--   size_text(n)    — байти: "1.5 GB", "12.0 MB", "512 KB"
--   repo_has(kind)  — чи є в репозиторіях невстановлені пакети типу kind (списків ще немає — true: невідомо)
--   server(id, title, icon) — рядок-перемикач вбудованого сервера (ssh, telnet...)
--   info            — sys.info()
info = sys.info()

function app(name, ...)
  local args = {...}
  return function() ui.launch("/rom/apps/" .. name .. "/" .. name .. ".lua", table.unpack(args)) end
end

function admin(fn)
  return function(...) ui.require_admin(fn, ...) end
end

function size_text(n)
  if n >= 1024 * 1024 * 1024 then return string.format("%.1f GB", n / (1024 * 1024 * 1024)) end
  if n >= 1024 * 1024 then return string.format("%.1f MB", n / (1024 * 1024)) end
  return string.format("%d KB", n // 1024)
end

function onoff(b) return b and _("on") or _("off") end

-- Пункт-перемикач сервера: запуск / зупинка (service.start/stop) від root
function server(id, title, icon)
  local function enabled()
    local i = service.info(id)
    return i ~= nil and i.enabled
  end
  return {
    icon = icon, name = title, admin = true, interval = 1000, -- могли увімкнути з оболонки
    value = function() return onoff(enabled()) end,
    open = function()
      local ok, err = (enabled() and service.stop or service.start)(id)
      if not ok and err then ui.notify(err) end
    end,
  }
end

function repo_has(kind)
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
