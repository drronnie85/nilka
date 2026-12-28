-- @name    Factory reset
-- @desc    Return the device to the factory state: OS settings, apps, users and everything in /home are removed. Media on the SD card and /flash/lua are kept
-- @author  nilka
-- @version 1.0
-- @icon    trash

-- Команда оболонки (вбудована /rom/bin, у PATH):
--   reset [--keep-wifi] [-y] [--reboot] [-n] [-v]
-- Параметри -> Пристрій -> Копія й скидання викликає `reset -y -v --reboot [--keep-wifi]` у консолі на екрані.
-- Коди виходу ($?): 0 — готово, 1 — скасовано, 2 — неправильні аргументи.

local getopt = require("getopt")
local B = require("backuplib")
local opts = getopt(arg, {
    usage = "reset [OPTIONS]",
    desc = _("Return the device to the factory state: OS settings, apps, users and everything in /home are removed. Media on the SD card and /flash/lua are kept"),
    {"k", "keep-wifi", _("keep WiFi networks and passwords")},
    {"y", "yes", _("don't ask for confirmation")},
    {"r", "reboot", _("reboot when done")},
    {"n", "dry-run", _("only show what would be removed")},
    {"v", "verbose", _("show every step")},
    max = 0,
})
local keep_wifi, yes, reboot, dry = opts.keep_wifi, opts.yes, opts.reboot, opts.dry_run
local function log(...) if opts.verbose then print(_(...)) end end

-- Простори ESP-IDF (nvs.net80211, phy, misc) — не наші, не чіпаємо
local function ours(ns)
    if ns:match("^u%d+%.") then return true end -- колишні особисті простори (тепер — ~/.config/nilka)
    return not ns:find(".", 1, true) and ns ~= "phy" and ns ~= "misc"
        and not (keep_wifi and ns == "wifi")
end

local packages = pkg.list() -- встановлені застосунки — видаляються разом з даними (purge)

local spaces = {}
for _i, ns in ipairs(prefs.spaces()) do
    if ours(ns) then spaces[#spaces + 1] = ns end
end
-- Стан «новий пристрій»: системні папки ОС на обох томах очищуються повністю — /etc (користувачі, fstab, сервіси,
-- джерела пакетів), /var (журнали, облік пакетів), /usr (застосунки), /home (усі домашні: файли, ~/appdata, ~/.config,
-- .sh_history, скріншоти; спільна /home/public). Справжні шляхи, а не bind: /etc і /home можуть вказувати на інший том,
-- а залишки на другому томі ожили б, щойно картку вийняти чи вставити. Решта (медіа в корені SD, /flash/lua) — не ОС.
local SYSTEM_DIRS = {"etc", "var", "usr", "home", "tmp"}
local files = {}
local function add_children(dir)
    for _i, e in ipairs(fs.list(dir) or {}) do files[#files + 1] = dir .. "/" .. e.name end
end
for _i, vol in ipairs({"/sd", "/flash"}) do
    for _j, d in ipairs(SYSTEM_DIRS) do add_children(vol .. "/" .. d) end
end
-- Домашню могли перенести (Параметри -> Пристрій -> Сховище -> Домашня папка: bind у /etc/fstab) — і її вміст
local home = fs.home()
if home and (home:match("^/sd/.") or home:match("^/flash/.")) and home ~= "/sd/home" and home ~= "/flash/home" then
    add_children(home)
end

if dry then
    local names = {}
    for _i, p in ipairs(packages) do names[#names + 1] = p.name end
    print(_("Apps: %s", #names > 0 and table.concat(names, " ") or "-"))
    print(_("Settings: %s", #spaces > 0 and table.concat(spaces, " ") or "-"))
    for _i, f in ipairs(files) do print(_("Remove: %s", f)) end
    if keep_wifi then print(_("WiFi networks are kept")) end
    os.exit(0)
end

if not yes then
    io.write(_("Reset settings? Type yes: "))
    local answer = io.read("l")
    if answer ~= "yes" then
        print(_("Cancelled"))
        os.exit(1)
    end
end

-- Спершу пакети: їхні сервіси описані в /etc/services.d, дані — в ~/appdata
for _i, p in ipairs(packages) do
    log("Removing app: %s", p.name)
    local ok, err = pkg.remove(p.name, true)
    if not ok then io.stderr:write("reset: ", p.name, ": ", tostring(err), "\n") end
end
for _i, f in ipairs(files) do
    if fs.exists(f) then
        log("Removing: %s", f)
        if not fs.remove_all(f) then io.stderr:write("reset: ", f, ": can't remove\n") end
    end
end
for _i, ns in ipairs(spaces) do
    log("Clearing settings: %s", ns)
    prefs.clear(ns)
end
if keep_wifi then log("WiFi networks are kept") end
-- Як на новому пристрої (users::begin при старті створює те саме) — щоб і без перезапуску було куди зайти
for _i, d in ipairs({"/home/root", "/home/nilka", "/home/public", "/var", "/var/lib", "/var/lib/service"}) do fs.mkdir(d) end
sys.log("[reset] settings cleared" .. (keep_wifi and " (WiFi kept)" or ""))

if reboot then
    B.reboot(_("Done.\nThe device will reboot in %d s", B.REBOOT_S))
elseif os.getenv("NILKA_RESTORE") ~= "1" then -- скидання — лише крок restore: далі ще файли з архіву
    print(_("Done; reboot to apply"))
end
