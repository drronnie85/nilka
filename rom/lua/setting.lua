-- Помічники для пунктів Параметрів (rom/share/settings: рядки-desklet): require "setting" — глобальні
--   app(name, ...)  — open: запустити /rom/apps/NAME/NAME.lua з аргументами
--   admin(fn)       — fn від root (ui.require_admin; не той пароль / скасували — нічого)
--   onoff(b)        — «увімк» / «вимк»
--   size_text(n)    — байти: "1.5 GB", "12.0 MB", "512 KB"
--   repo_has(kind)  — чи є в репозиторіях невстановлені пакети типу kind (списків ще немає — true: невідомо)
--   server(id, title, icon) — рядок-перемикач вбудованого сервера (ssh, telnet...)
--   info            — sys.info()
info = sys.info()

direct = setmetatable({}, {__mode = "k"}) -- open() без аргументів -> шлях: стіл відкриє сам, без запуску скрипта рядка

function app(name, ...)
  local args = {...}
  local path = "/rom/apps/" .. name .. "/" .. name .. ".lua"
  local f = function() ui.launch(path, table.unpack(args)) end
  if #args == 0 then direct[f] = path end
  return f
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
  local known, left = false, false
  require("pkgrepo").each(function() end, function(name, _version, k)
    known = true
    if k == kind and not pkg.info(name) then left = true end
  end)
  return left or not known
end
