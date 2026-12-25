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
  {"v", "verbose", _("show every file")},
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

local names, files, bytes, groups = {}, 0, 0.0, {}

local function excluded(path, name)
  for _i, p in ipairs(patterns) do
    if path:match(p) or name:match(p) then return true end
  end
  return false
end

local function add_file(path, size, group)
  names[#names + 1] = path
  files = files + 1
  bytes = bytes + size
  group.files, group.bytes = group.files + 1, group.bytes + size
end

local function walk(dir, group)
  names[#names + 1] = dir -- і порожні папки теж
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
  local group = {path = path, files = 0, bytes = 0.0}
  groups[#groups + 1] = group
  if fs.is_dir(path) then walk(path, group) else add_file(path, fs.size(path) or 0, group) end
end

for _i, s in ipairs(B.SOURCES) do
  if fs.exists(s) then add_source(s) end
end
for _i, s in ipairs(opts.include or {}) do
  local p = fs.path(s)
  if not fs.exists(p) then die(_("%s: no such file", s)) end
  local top, ok = p:match("^/([^/]+)"), false
  for _j, t in ipairs(B.TOPS) do ok = ok or t == top end
  if not ok then die(_("%s: only files from /sd, /flash and system folders", p), 2) end
  add_source(p)
end

if opts.dry_run then
  if opts.verbose then
    for _i, n in ipairs(names) do print(n) end
  end
  for _i, g in ipairs(groups) do print(string.format("%9s %6d  %s", B.size_text(g.bytes), g.files, g.path)) end
  print(string.format("%9s %6d  %s", B.size_text(bytes), files, _("total (before compression)")))
  os.exit(0)
end

-- ---------------------------------------------------------------- архів

local host = wifi.hostname()
local PREFIX = (host:match("^nilka") and "" or "nilka-") .. host .. "-" -- типове ім'я вже nilka-xxyyzz
local file = args[1] and fs.path(args[1])
if file and fs.is_dir(file) then die(_("%s is a folder", file), 2) end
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

local t = B.tmpdir()
fs.mkdir(t .. "/" .. B.META)
local function write(p, s)
  local f = io.open(p, "wb")
  local ok = f and f:write(s) and f:close()
  if not ok then
    fs.remove_all(t)
    die(_("can't write %s", p))
  end
end

local rows = {}
for _i, p in ipairs(prefs.list()) do
  if B.ours(p.ns) then rows[#rows + 1] = string.format("{%q, %q, %q},", p.ns, p.key, p.value) end
end
write(t .. "/" .. B.META .. "/prefs.lua", "return {\n" .. table.concat(rows, "\n") .. "\n}\n")
write(t .. "/" .. B.META .. "/info.lua", string.format(
  "return {format = 1, version = %q, board = %q, mac = %q, host = %q, date = %q}\n",
  sys.version(), sys.info().board or "", wifi.mac(), wifi.hostname(), os.date("%Y-%m-%d %H:%M")))
write(t .. "/files", B.META .. "/info.lua\n" .. B.META .. "/prefs.lua\n" .. table.concat(names, "\n") .. "\n")

say(_("Creating %s ...", file))
-- zip пише поруч і перейменовує: невдача не псує наявний архів (тоді він лишається старий — тому дивимось і на код виходу)
local before = fs.exists(file) and fs.size(file)
local ok = B.sh("cd " .. B.quote(t) .. " && zip " .. ((opts.verbose and not opts.quiet) and "" or "-q ") ..
  "-@ " .. B.quote(file) .. " < files")
fs.remove_all(t)
if not ok and before and fs.size(file) == before then die(_("can't create %s", file)) end
if not B.sh("unzip -t -q " .. B.quote(file)) then die(_("can't create %s", file)) end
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
