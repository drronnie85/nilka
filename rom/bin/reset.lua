-- @name    Factory reset
-- @desc    Reset OS settings and remove installed apps with their data. User files are kept
-- @author  nilka
-- @version 1.0
-- @icon    trash

-- Команда оболонки (вбудована /rom/bin, у PATH):
--   reset [--keep-wifi] [-y] [--reboot] [-n]
-- Налаштування -> Система -> Скидання налаштувань викликає `reset -y --reboot [--keep-wifi]`.
-- Коди виходу ($?): 0 — готово, 1 — скасовано, 2 — неправильні аргументи.

local getopt = require("getopt")
local opts = getopt(arg, {
    usage = "reset [OPTIONS]",
    desc = _("Reset OS settings and remove installed apps with their data. User files are kept"),
    {"k", "keep-wifi", _("keep WiFi networks and passwords")},
    {"y", "yes", _("don't ask for confirmation")},
    {"r", "reboot", _("reboot when done")},
    {"n", "dry-run", _("only show what would be removed")},
    max = 0,
})
local keep_wifi, yes, reboot, dry = opts.keep_wifi, opts.yes, opts.reboot, opts.dry_run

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
-- Сервіси — до fstab: /etc ще вказує туди, куди вказував
-- Кеш індексів репозиторіїв і список джерел — теж налаштування; користувачі — до типових (root і nilka, пароль nilka)
local files = {"/etc/services.d", "/etc/fstab", "/flash/etc/fstab", "/etc/pkg", "/var/lib/pkg/lists",
               "/etc/passwd", "/etc/group", "/etc/shadow"}
-- Особисті налаштування (шпалери, статусбар, звук, мова) — у домашніх папках; до видалення /etc/passwd
for _i, u in ipairs(users.list()) do
    if u.home and u.home ~= "" then files[#files + 1] = u.home .. "/.config/nilka" end
end

local names = {}
for _i, p in ipairs(packages) do names[#names + 1] = p.name end
print(_("Apps: %s", #names > 0 and table.concat(names, " ") or "-"))
print(_("Settings: %s", #spaces > 0 and table.concat(spaces, " ") or "-"))
for _i, f in ipairs(files) do
    if fs.exists(f) then print(_("Remove: %s", f)) end
end
if keep_wifi then print(_("WiFi networks are kept")) end
if dry then os.exit(0) end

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
    local ok, err = pkg.remove(p.name, true)
    if not ok then io.stderr:write("reset: ", p.name, ": ", tostring(err), "\n") end
end
for _i, f in ipairs(files) do
    if fs.exists(f) then fs.remove_all(f) end
end
for _i, ns in ipairs(spaces) do prefs.clear(ns) end
sys.log("[reset] settings cleared" .. (keep_wifi and " (WiFi kept)" or ""))

if reboot then
    print(_("Done, rebooting"))
    sys.sleep(300)
    sys.reboot()
else
    print(_("Done; reboot to apply"))
end
