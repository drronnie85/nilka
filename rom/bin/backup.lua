-- @name    backup
-- @desc    Back up the device to one .zip: users, home folders, apps, services, settings
-- @author  nilka
-- @version 2.0
-- @icon    save

-- Команда оболонки (вбудована /rom/bin), лише root; назад — restore.
--   backup [-i PATH]... [-x PATTERN]... [-k N] [-n] [-v] [-q] [FILE]      backup -l
-- В архіві: /etc (користувачі, паролі, fstab, сервіси, розклад), /home (усі домашні: файли, стан і налаштування застосунків),
-- /usr (застосунки — щоб відновити й без мережі), /var/lib/pkg (облік пакетів), /var/lib/service (дані їхніх сервісів), налаштування prefs (з паролями WiFi, ключами SSH).
-- Немає: кешів (папки з файлом CACHEDIR.TAG — fs.cache_dir(), напр. тайли карт; списки репозиторіїв), журналів, /tmp, /rom,
-- чужих томів під bind-монтуванням, медіа в корені картки (треба — -i /sd/music).
-- Пам'яті обмаль (без PSRAM), тож у два заходи: скрипт складає перелік і передає роботу zip (os.exec), а той наприкінці кличе
-- backup знову (NILKA_BACKUP_DIR — папка з тимчасовими файлами) — перевірити архів і прибрати.
-- Коди виходу: 0 — готово, 1 — помилка (зокрема частину файлів пропущено), 2 — неправильні аргументи.

local getopt = require("getopt")
local B = require("backuplib")

local opts, args = getopt(arg, {
  usage = "backup [OPTIONS] [FILE]",
  desc = _("Back up the device to one .zip: users, home folders, apps, services, settings"),
  {"i", "include", _("also this file or folder"), arg = "PATH", multi = true},
  {"x", "exclude", _("skip files matching PATTERN (name or full path, * and ?)"), arg = "PATTERN", multi = true},
  {"k", "keep", _("keep only N newest backups"), arg = "N"},
  {"l", "list", _("list backups")},
  {"n", "dry-run", _("only show what would be saved")},
  {"v", "verbose", _("show every step and file")},
  {"q", "quiet", _("print only errors")},
  max = 1,
})

local function die(msg, code)
  io.stderr:write("backup: ", msg, "\n")
  os.exit(code or 1)
end

local function say(s) if not opts.quiet then print(s) end end

if not users.is_root() then die(_("must be root (try sudo backup)")) end

local keep = opts.keep and math.tointeger(tonumber(opts.keep))
if opts.keep and (not keep or keep < 1) then die(_("-k needs a number from 1"), 2) end

if opts.list then
  local any = false
  for _i, dir in ipairs({"/sd/backup", "/flash/backup"}) do
    for _j, e in ipairs(fs.list(dir) or {}) do
      if not e.dir and e.name:lower():match("%.zip$") then
        print(string.format("%9s  %s", B.size_text(e.size), dir .. "/" .. e.name))
        any = true
      end
    end
  end
  if not any then print(_("No backups")) end
  os.exit(0)
end

local PREFIX = wifi.hostname()
PREFIX = (PREFIX:match("^nilka") and "" or "nilka-") .. PREFIX .. "-" -- типове ім'я вже nilka-xxyyzz

-- ---------------------------------------------------------------- другий захід: архів готовий

local ready = os.getenv("NILKA_BACKUP_DIR")
if ready then
  local file = args[1]
  local ok, good, old_size = fs.exists(ready .. "/ok"), fs.exists(ready .. "/good"), nil
  local f = io.open(ready .. "/size", "r")
  if f then
    old_size = f:read("n")
    f:close()
  end
  fs.remove_all(ready)
  -- zip пише поруч і перейменовує: невдача не псує наявний архів (тоді він лишається старий — тому дивимось і на код виходу)
  if not ok and (not fs.exists(file) or fs.size(file) == old_size) then die(_("can't create %s", file)) end
  if not good then die(_("can't create %s", file)) end
  say(_("Done: %s (%s)", file, B.size_text(fs.size(file) or 0)))

  if keep then
    local dir, old = file:match("^(.*)/"), {}
    for _i, e in ipairs(fs.list(dir) or {}) do
      if not e.dir and e.name:sub(1, #PREFIX) == PREFIX and e.name:sub(#PREFIX + 1):match("^%d%d%d%d%d%d%d%d%-%d%d%d%d%d%d%.zip$") then
        old[#old + 1] = e.name
      end
    end
    table.sort(old)
    for i = 1, #old - keep do
      if fs.remove(dir .. "/" .. old[i]) then say(_("Removed old: %s", old[i])) end
    end
  end
  if not ok then die(_("some files were skipped (see above)")) end
  os.exit(0)
end

-- ---------------------------------------------------------------- що зберігати

local patterns = {}
for _i, p in ipairs(opts.exclude or {}) do
  local s = p:gsub("[%^%$%(%)%%%.%[%]%+%-]", "%%%0"):gsub("%*", ".*"):gsub("%?", ".")
  patterns[#patterns + 1] = "^" .. s .. "$"
end

-- Ніколи: списки репозиторіїв (pkg update), самі копії; системні папки томів — вони вже є як /etc, /home... (для -i /sd)
local skip = {["/var/lib/pkg/lists"] = true}
for _i, vol in ipairs({"/sd", "/flash"}) do
  for _j, d in ipairs({"etc", "home", "usr", "var", "tmp", "backup"}) do skip[vol .. "/" .. d] = true end
end
-- Bind-монтування всередині (як tar --one-file-system): /home/nilka/music -> /sd/music — не домашня папка
local source = {}
for _i, s in ipairs(B.SOURCES) do source[s] = true end
local fstab = io.open("/etc/fstab", "r")
if fstab then
  for line in fstab:lines() do
    local dst = line:match("^%s*[^#%s]%S*%s+(%S+)")
    if dst and not source[dst] then skip[dst] = true end
  end
  fstab:close()
end

-- Імена — одразу у файл для `zip -@`, а не в таблицю: без PSRAM пам'яті обмаль
local t, list_file
local files, bytes, groups = 0, 0.0, {}
local function put(name)
  if list_file then list_file:write(name, "\n")
  elseif opts.verbose and not opts.quiet then print(name) end
end

local function excluded(path, name)
  for _i, p in ipairs(patterns) do
    if path:match(p) or name:match(p) then return true end
  end
  return false
end

local function add_file(path, size, group)
  put(path)
  files = files + 1
  bytes = bytes + size
  group.files, group.bytes = group.files + 1, group.bytes + size
end

local function walk(dir, group)
  put(dir) -- і порожні папки теж
  local list = fs.list(dir) or {}
  for _i, e in ipairs(list) do
    if not e.dir and e.name:upper() == "CACHEDIR.TAG" then -- кеш: лише сама папка з позначкою
      add_file(dir .. "/" .. e.name, e.size, group)
      if opts.verbose and not opts.quiet then print(_("cache, skipped: %s", dir)) end
      return
    end
  end
  for _i, e in ipairs(list) do
    local p = dir .. "/" .. e.name
    if not skip[p] and not excluded(p, e.name) then
      if e.dir then walk(p, group) else add_file(p, e.size, group) end
    end
  end
end

local function add_source(path)
  collectgarbage()
  local group = {path = path, files = 0, bytes = 0.0}
  groups[#groups + 1] = group
  if fs.is_dir(path) then walk(path, group) else add_file(path, fs.size(path) or 0, group) end
end

local function log(...) if opts.verbose and not opts.quiet then print(_(...)) end end
local includes = {}
for _i, s in ipairs(opts.include or {}) do
  local p = fs.path(s)
  if not fs.exists(p) then die(_("%s: no such file", s)) end
  local top, ok = p:match("^/([^/]+)"), false
  for _j, name in ipairs(B.TOPS) do ok = ok or name == top end
  if not ok then die(_("%s: only files from /sd, /flash and system folders", p), 2) end
  includes[#includes + 1] = p
end

local file = args[1] and fs.path(args[1])
if file and fs.is_dir(file) then die(_("%s is a folder", file), 2) end

local function fail(name)
  local p = t .. "/" .. name
  if list_file then list_file:close() end
  fs.remove_all(t)
  die(_("can't write %s", p))
end
if not opts.dry_run then
  t = B.tmpdir()
  fs.mkdir(t .. "/" .. B.META)
  list_file = io.open(t .. "/files", "wb") or fail("files")
  put(B.META .. "/info.lua")
  put(B.META .. "/prefs.lua")
end

for _i, s in ipairs(B.SOURCES) do
  if fs.exists(s) then
    log("Reading %s ...", s)
    add_source(s)
  end
end
for _i, p in ipairs(includes) do add_source(p) end
if list_file then
  local ok = list_file:close()
  list_file = nil
  if not ok then fail("files") end
end

if opts.dry_run then
  for _i, g in ipairs(groups) do print(string.format("%9s %6d  %s", B.size_text(g.bytes), g.files, g.path)) end
  print(string.format("%9s %6d  %s", B.size_text(bytes), files, _("total (before compression)")))
  os.exit(0)
end

-- ---------------------------------------------------------------- архів

if not file then
  fs.mkdir(B.dir())
  -- Час ще не синхронізовано (1970) — номер замість дати
  local stamp = os.time() > 1600000000 and os.date("%Y%m%d-%H%M%S") or nil
  if not stamp then
    local n = 1
    while fs.exists(string.format("%s/%s%d.zip", B.dir(), PREFIX, n)) do n = n + 1 end
    stamp = tostring(n)
  end
  file = B.dir() .. "/" .. PREFIX .. stamp .. ".zip"
elseif not file:match("%.[^/]*$") then
  file = file .. ".zip" -- так само зробить zip
end

local f = io.open(t .. "/" .. B.META .. "/prefs.lua", "wb") or fail("prefs.lua")
f:write("return {\n")
for _i, p in ipairs(prefs.list()) do
  if B.ours(p.ns) then f:write(string.format("{%q, %q, %q},\n", p.ns, p.key, p.value)) end
end
if not f:write("}\n") or not f:close() then fail("prefs.lua") end
f = io.open(t .. "/" .. B.META .. "/info.lua", "wb") or fail("info.lua")
if not f:write(string.format(
  "return {format = 1, version = %q, board = %q, mac = %q, host = %q, date = %q}\n",
  sys.version(), sys.info().board or "", wifi.mac(), wifi.hostname(), os.date("%Y-%m-%d %H:%M"))) or not f:close() then
  fail("info.lua")
end
if fs.exists(file) then
  f = io.open(t .. "/size", "w")
  if f then f:write(string.format("%d", fs.size(file))) f:close() end
end

say(_("Creating %s ...", file))
local q = B.quote
os.exec("cd " .. q(t) .. " && zip " .. ((opts.verbose and not opts.quiet) and "" or "-q ") .. "-@ " .. q(file) .. " < files && echo > ok; unzip -t -q " .. q(file) .. " && echo > good; " ..
  "NILKA_BACKUP_DIR=" .. q(t) .. " backup" .. (opts.verbose and " -v" or "") .. (opts.quiet and " -q" or "") ..
  (keep and " -k " .. keep or "") .. " " .. q(file))
