-- Спільне для команд backup і restore (/rom/bin).
local M = {}

M.META = "nilka-backup" -- опис і налаштування всередині архіву: info.lua, prefs.lua
M.SOURCES = {"/etc", "/home", "/usr", "/var/lib/pkg", "/var/lib/service"}
M.TOPS = {"etc", "home", "usr", "var", "sd", "flash"} -- звідки файли можуть бути в архіві

-- Простори prefs ОС (як у reset): без системних ESP-IDF (з '.'), phy, misc
function M.ours(ns)
  return not ns:find(".", 1, true) and ns ~= "phy" and ns ~= "misc"
end

function M.dir()
  return (fs.is_dir("/sd") and fs.info("/sd")) and "/sd/backup" or "/flash/backup"
end

function M.quote(s) return "'" .. tostring(s):gsub("'", "'\\''") .. "'" end

-- Команда бере стільки ж пам'яті, скільки й скрипт, тож перед нею — зібрати сміття; забракло — невдача, а не помилка
-- скрипта (інакше лишились би тимчасові файли)
function M.sh(cmd)
  collectgarbage()
  local done, ok = pcall(os.execute, cmd)
  if not done then io.stderr:write(tostring(ok), "\n") end
  return done and ok and true or false
end

-- Тимчасові файли (prefs.lua з паролями) — у папці копій: її читає лише root (/tmp — усі)
function M.tmpdir()
  fs.mkdir(M.dir())
  local d = string.format("%s/.tmp-%d", M.dir(), sys.millis())
  fs.remove_all(d)
  fs.mkdir(d)
  return d
end

function M.size_text(n)
  if n >= 1048576 then return string.format("%.1f MB", n / 1048576) end
  return string.format("%d KB", math.ceil(n / 1024))
end

-- Перезапуск у кінці reset / restore: напис і пауза, щоб його встигли прочитати
M.REBOOT_S = 5
function M.reboot(text)
  print("\n" .. text)
  io.stdout:flush()
  sys.sleep(M.REBOOT_S * 1000)
  sys.reboot()
end

return M
