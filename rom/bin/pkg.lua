-- @name    pkg
-- @desc    Package manager: install apps from repositories or zip, upgrade, remove
-- @author  nilka
-- @version 1.4

-- Команда оболонки (вбудована /rom/bin). Коди виходу: 0 — готово, 1 — помилка, 2 — неправильні аргументи.
-- Репозиторій — база URL з index.lua (return {packages = {{name, version, title, desc, author, depends, file,
-- size, sha256}, ...}}); пакет — база .. "/" .. file. Список — /etc/pkg/sources.list (рядок — URL, # — коментар;
-- немає файлу — створюється з типовим репозиторієм (rom/lua/pkgrepo.lua)). Кеш індексів — /var/lib/pkg/lists/.
-- Залежності: depends = {"gps", "uart>=1.1"} — ставляться/оновлюються перед пакетом; видалити пакет, від якого
-- залежать інші, можна лише з -f. Бібліотеки (lib/ архіву) — у pkg.dirs().lib, вона в package.path.
-- Залізо: requires = {"screen", "uart|ext"} (sys.has) — немає — відмова до завантаження (-f — все одно).
-- Дозволи: перед встановленням — що просять скрипти пакета (@permission) і чи хоче він сервісів від root
-- (install.lua root = "навіщо"). На root питає (y), без термінала — лише з --root. В індексі — permissions = {...}, root:
-- архів, що просить більше, ніж сказано в індексі, без термінала не ставиться.
-- Код — частинами: pkgget (update, install, upgrade) і pkgcmd (решта) з /rom/lua: разом вони займали 50 КБ, а без PSRAM
-- поруч ще має вміститись TLS.
local function usage(to)
    to:write([[
usage: pkg update                 (download repository indexes)
       pkg search [WORD]
       pkg install [-f] [--nodeps] [--root] NAME|FILE.zip...
                             (-f: also without hardware from requires; --root: let its services run as root)
       pkg upgrade [--root] [NAME...]
       pkg sources | pkg source add|rm URL
       pkg remove [-f] NAME...     (app data kept)
       pkg purge [-f] NAME...      (with app data)
       pkg autoremove         (libraries nothing depends on)
       pkg list
       pkg avail             (repository packages, one per line, tab-separated: for programs)
       pkg info NAME|FILE.zip
       pkg files NAME
       pkg owner PATH
]])
end

local ALIAS = {ls = "list", add = "install", rm = "remove", show = "info", sources = "source"}
local cmd = arg[1]
local rest = {table.unpack(arg, 2)}
rest[0] = "pkg " .. tostring(cmd)
local name = ALIAS[cmd] or cmd

if cmd == nil then
    usage(io.stderr)
    os.exit(2)
elseif cmd == "-h" or cmd == "--help" or cmd == "help" then
    usage(io.stdout)
else
    local get = name == "install" or name == "update" or name == "upgrade"
    local run = require(get and "pkgget" or "pkgcmd")[name]
    if not run then
        io.stderr:write("pkg: unknown command ", cmd, "\n")
        usage(io.stderr)
        os.exit(2)
    end
    run(rest, cmd)
end
