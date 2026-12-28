-- @name    restore
-- @desc    Restore the device from a backup, or only some files from it
-- @author  nilka
-- @version 1.0
-- @icon    download

-- Команда оболонки (вбудована /rom/bin), лише root; архів робить backup.
--   restore [-y] [-r] [-v] FILE         — усе: перевірка архіву, скидання (reset), файли й налаштування з архіву
--   restore [-y] FILE PATH...      — лише ці файли/папки, без скидання; налаштування не чіпає
--   restore -l FILE [PATH...]      — що в архіві;   restore -n ... — лише показати
-- Архів з іншого пристрою: ім'я в мережі, ключі SSH, сполучений модуль (інша плата — і екран) лишаються свої.
-- Усе — у два заходи, щоб на пристрої без PSRAM не тримати в пам'яті дві Lua: скрипт перевіряє архів і передає роботу оболонці
-- (os.exec: reset, unzip), а та наприкінці кличе restore знову (NILKA_RESTORE_DIR — тимчасова папка) — повернути налаштування.
-- Коди виходу: 0 — готово, 1 — помилка/скасовано, 2 — неправильні аргументи.

local getopt = require("getopt")
local B = require("backuplib")

local opts, args = getopt(arg, {
  usage = "restore [OPTIONS] FILE [PATH...]",
  desc = _("Restore the device from a backup, or only some files from it"),
  {"l", "list", _("list files in the backup")},
  {"n", "dry-run", _("only show what would be done")},
  {"y", "yes", _("don't ask for confirmation")},
  {"r", "reboot", _("reboot when done")},
  {"v", "verbose", _("show every step and file")},
  min = 1,
})

local function log(...) if opts.verbose then print(_(...)) end end
local unzip = opts.verbose and "unzip -o -d / " or "unzip -q -o -d / "

local function die(msg, code)
  io.stderr:write("restore: ", msg, "\n")
  os.exit(code or 1)
end

if not users.is_root() then die(_("must be root (try sudo restore)")) end

local ready = os.getenv("NILKA_RESTORE_DIR") -- другий захід
local file = ready and args[1] or fs.path(args[1])
if not ready and not fs.exists(file) and not args[1]:find("/", 1, true) then file = B.dir() .. "/" .. args[1] end -- лише ім'я — з папки копій
if not ready and not fs.exists(file) then die(_("%s: no such file", args[1])) end

-- Шляхи в архіві — без '/' на початку; можна й так, як їх показує -l
local paths = {}
for i = 2, #args do
  local p, listed = args[i], false
  for _i, t in ipairs(B.TOPS) do listed = listed or p:match("^" .. t .. "/") ~= nil end
  paths[#paths + 1] = B.quote(listed and p or fs.path(p):sub(2))
end
local only = table.concat(paths, " ")

-- Дані з архіву — лише таблиця, без коду (load з порожнім оточенням)
local function load_data(p)
  local f = io.open(p, "rb")
  if not f then return nil end
  local s = f:read("a")
  f:close()
  local fn = load(s, "=" .. p, "t", {})
  if not fn then return nil end
  local ok, v = pcall(fn)
  return ok and type(v) == "table" and v or nil
end

local function finish()
  if opts.reboot then
    B.reboot(_("Done.\nThe device will reboot in %d s", B.REBOOT_S))
  else
    print(_("Done; reboot to apply"))
  end
end

local t = ready or B.tmpdir()
if not ready then B.sh("unzip -q -o -d " .. B.quote(t) .. " " .. B.quote(file) .. " " .. B.META) end
local info = load_data(t .. "/" .. B.META .. "/info.lua")
local saved = load_data(t .. "/" .. B.META .. "/prefs.lua")
if not info or not saved then
  fs.remove_all(t)
  die(_("%s is not a nilka backup", file))
end

local other = info.mac ~= wifi.mac()
local other_board = info.board ~= sys.info().board
local function own(ns, key)
  if other_board and ns == "display" then return true end
  return other and ((ns == "ssh" and key ~= "enabled") or ns == "ext" or (ns == "wifi" and key == "host"))
end
local COPY = B.dir() .. "/.restore.zip" -- копія архіву, якщо він лежав у тому, що стирає скидання

if ready then
  local reset, ok = fs.exists(t .. "/reset"), fs.exists(t .. "/ok")
  if not reset then
    fs.remove_all(t)
    fs.remove(COPY)
    die(_("reset failed"))
  end
  log("Restoring settings...")
  for _i, row in ipairs(saved) do
    if type(row) == "table" and type(row[1]) == "string" and B.ours(row[1]) and not own(row[1], row[2]) then
      prefs.set(row[1], tostring(row[2]), tostring(row[3]))
    end
  end
  for _i, row in ipairs(load_data(t .. "/mine.lua") or {}) do prefs.set(row[1], row[2], row[3]) end
  fs.remove_all(t)
  fs.remove(COPY)
  sys.log("[restore] restored from " .. file)
  if not ok then io.stderr:write("restore: ", _("some files were not restored (see above)"), "\n") end
  finish()
  os.exit(ok and 0 or 1)
end
saved = nil

local function leave(code, msg)
  fs.remove_all(t)
  if msg then die(msg, code) end
  os.exit(code)
end

print(_("Backup: %s, %s, %s", tostring(info.host), tostring(info.date), tostring(info.version)))

if opts.list then leave(B.sh("unzip -l " .. B.quote(file) .. " " .. only) and 0 or 1) end

local function confirm(text)
  if opts.yes then return end
  io.write(text)
  if io.read("l") ~= "yes" then
    print(_("Cancelled"))
    leave(1)
  end
end

-- ---------------------------------------------------------------- лише вибрані файли

if only ~= "" then
  local p = io.popen("unzip -l " .. B.quote(file) .. " " .. only)
  local list = p:read("a")
  p:close()
  if list:match("(%d+) files%s*$") == "0" then leave(1, _("no such files in the backup")) end
  io.write(list)
  if opts.dry_run then leave(0) end
  confirm(_("These files will be overwritten. Type yes: "))
  if not B.sh(unzip .. B.quote(file) .. " " .. only) then
    leave(1, _("some files were not restored (see above)"))
  end
  fs.remove_all(t)
  if opts.reboot then finish() else print(_("Done")) end
  os.exit(0)
end

-- ---------------------------------------------------------------- увесь пристрій

-- Спершу весь архів: після скидання повертатись уже нікуди
print(_("Checking the archive..."))
if not B.sh("unzip -t -q " .. B.quote(file)) then leave(1, _("the archive is damaged, nothing changed")) end

if other then
  print(_("The backup is from another device (%s): network name, SSH keys and the extension module stay as they are",
    tostring(info.board)))
end
if opts.dry_run then leave(B.sh("unzip -l " .. B.quote(file)) and 0 or 1) end
confirm(_("Everything on the device (apps, users, /home) will be replaced. Type yes: "))

-- Архів усередині того, що стирає скидання, — спершу копія в папку копій
local function in_system_dirs(p)
  p = p:lower()
  for _i, top in ipairs({"home", "etc", "var", "usr", "tmp"}) do
    for _j, pre in ipairs({"/", "/sd/", "/flash/"}) do
      local d = pre .. top .. "/"
      if p:sub(1, #d) == d then return true end
    end
  end
  return false
end
local src = file
if in_system_dirs(file) then
  fs.mkdir(B.dir())
  src = COPY
  log("Copying the archive to %s", src)
  if not B.sh("cp " .. B.quote(file) .. " " .. B.quote(src)) then
    fs.remove(src)
    leave(1, _("can't copy %s", file))
  end
end

-- Своє, що скидання зітре, а в архіві — чуже
local f = io.open(t .. "/mine.lua", "wb")
local written = f and f:write("return {\n")
for _i, p in ipairs(prefs.list()) do
  if own(p.ns, p.key) then written = written and f:write(string.format("{%q, %q, %q},\n", p.ns, p.key, p.value)) end
end
if not (written and f:write("}\n") and f:close()) then leave(1, _("can't write %s", t .. "/mine.lua")) end

local q = B.quote
local function step(text) return opts.verbose and "echo " .. q(text) .. "; " or "" end
-- Лише відомі папки з архіву — нічого поза ними
os.exec(step(_("Resetting the device...")) .. "NILKA_RESTORE=1 reset -y" .. (opts.verbose and " -v" or "") .. " && echo > " .. q(t .. "/reset") .. "; " ..
  "if [ -e " .. q(t .. "/reset") .. " ]; then " .. step(_("Restoring files...")) ..
  unzip .. q(src) .. " " .. table.concat(B.TOPS, " ") .. " && echo > " .. q(t .. "/ok") .. "; fi; " ..
  "NILKA_RESTORE_DIR=" .. q(t) .. " restore" .. (opts.verbose and " -v" or "") .. (opts.reboot and " -r" or "") .. " " .. q(file))
