-- @name    restore
-- @desc    Restore the device from a backup, or only some files from it
-- @author  nilka
-- @version 1.0
-- @icon    download

-- Команда оболонки (вбудована /rom/bin), лише root; архів робить backup.
--   restore [-y] [-r] FILE         — усе: перевірка архіву, скидання (reset), файли й налаштування з архіву
--   restore [-y] FILE PATH...      — лише ці файли/папки, без скидання; налаштування не чіпає
--   restore -l FILE [PATH...]      — що в архіві;   restore -n ... — лише показати
-- Архів з іншого пристрою: ім'я в мережі, ключі SSH, сполучений модуль (інша плата — і екран) лишаються свої.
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
  min = 1,
})

local function die(msg, code)
  io.stderr:write("restore: ", msg, "\n")
  os.exit(code or 1)
end

if not users.is_root() then die(_("must be root (try sudo restore)")) end

local file = fs.path(args[1])
if not fs.exists(file) and not args[1]:find("/", 1, true) then file = B.dir() .. "/" .. args[1] end -- лише ім'я — з папки копій
if not fs.exists(file) then die(_("%s: no such file", args[1])) end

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

local t = B.tmpdir()
B.sh("unzip -q -o -d " .. B.quote(t) .. " " .. B.quote(file) .. " " .. B.META)
local info = load_data(t .. "/" .. B.META .. "/info.lua")
local saved = load_data(t .. "/" .. B.META .. "/prefs.lua")
fs.remove_all(t)
if not info or not saved then die(_("%s is not a nilka backup", file)) end
print(_("Backup: %s, %s, %s", tostring(info.host), tostring(info.date), tostring(info.version)))

if opts.list then os.exit(B.sh("unzip -l " .. B.quote(file) .. " " .. only) and 0 or 1) end

local function confirm(text)
  if opts.yes then return end
  io.write(text)
  if io.read("l") ~= "yes" then
    print(_("Cancelled"))
    os.exit(1)
  end
end

local function finish()
  if opts.reboot then
    print(_("Done, rebooting"))
    sys.sleep(300)
    sys.reboot()
  else
    print(_("Done; reboot to apply"))
  end
end

-- ---------------------------------------------------------------- лише вибрані файли

if only ~= "" then
  local p = io.popen("unzip -l " .. B.quote(file) .. " " .. only)
  local list = p:read("a")
  p:close()
  if list:match("(%d+) files%s*$") == "0" then die(_("no such files in the backup")) end
  io.write(list)
  if opts.dry_run then os.exit(0) end
  confirm(_("These files will be overwritten. Type yes: "))
  if not B.sh("unzip -q -o -d / " .. B.quote(file) .. " " .. only) then
    die(_("some files were not restored (see above)"))
  end
  if opts.reboot then finish() else print(_("Done")) end
  os.exit(0)
end

-- ---------------------------------------------------------------- увесь пристрій

-- Спершу весь архів: після скидання повертатись уже нікуди
print(_("Checking the archive..."))
if not B.sh("unzip -t -q " .. B.quote(file)) then die(_("the archive is damaged, nothing changed")) end

local other = info.mac ~= wifi.mac()
local other_board = info.board ~= sys.info().board
local function own(ns, key)
  if other_board and ns == "display" then return true end
  return other and ((ns == "ssh" and key ~= "enabled") or ns == "ext" or (ns == "wifi" and key == "host"))
end
if other then
  print(_("The backup is from another device (%s): network name, SSH keys and the extension module stay as they are",
    tostring(info.board)))
end
if opts.dry_run then os.exit(B.sh("unzip -l " .. B.quote(file)) and 0 or 1) end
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
  src = B.dir() .. "/.restore.zip"
  if not B.sh("cp " .. B.quote(file) .. " " .. B.quote(src)) then
    fs.remove(src)
    die(_("can't copy %s", file))
  end
end

local mine = {}
for _i, p in ipairs(prefs.list()) do
  if own(p.ns, p.key) then mine[#mine + 1] = p end
end

if not B.sh("reset -y > /dev/null") then
  if src ~= file then fs.remove(src) end
  die(_("reset failed"))
end
-- Лише відомі папки з архіву — нічого поза ними
local ok = B.sh("unzip -q -o -d / " .. B.quote(src) .. " " .. table.concat(B.TOPS, " "))
for _i, row in ipairs(saved) do
  if type(row) == "table" and type(row[1]) == "string" and B.ours(row[1]) and not own(row[1], row[2]) then
    prefs.set(row[1], tostring(row[2]), tostring(row[3]))
  end
end
for _i, p in ipairs(mine) do prefs.set(p.ns, p.key, p.value) end
if src ~= file then fs.remove(src) end
sys.log("[restore] restored from " .. file)
if not ok then io.stderr:write("restore: ", _("some files were not restored (see above)"), "\n") end
finish()
os.exit(ok and 0 or 1)
