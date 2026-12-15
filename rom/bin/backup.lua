-- @name    backup
-- @desc    Back up the device to one .zip and restore it: users, home folders, apps, services, settings
-- @author  nilka
-- @version 1.0
-- @icon    save

-- Команда оболонки (вбудована /rom/bin), лише root:
--   backup [create] [FILE]           — архів; за замовчуванням /sd/backup/nilka-<ім'я>-<дата>.zip (без картки — /flash/backup)
--   backup list                      — наявні архіви
--   backup restore [-y] [-r] FILE    — повернути стан з архіву (спершу скидання, як `reset`); -r — перезапуск
-- Що в архіві: /etc (користувачі, паролі, fstab, сервіси, джерела пакетів), /home (усі домашні), /usr (застосунки),
-- /var/lib/pkg (облік пакетів), налаштування prefs (і паролі WiFi) — nilka-backup/prefs.lua, опис — nilka-backup/info.lua.
-- Архів містить хеші паролів і паролі WiFi: папки /sd/backup і /flash/backup читає лише root; копіювати його — обережно.
-- Відновлення пише лише etc/ home/ usr/ var/ з архіву (інші імена ігноруються) і prefs наших просторів.
-- Коди виходу: 0 — готово, 1 — помилка/скасовано, 2 — неправильні аргументи.

local USAGE = [[
usage: backup [create] [FILE]
       backup list
       backup restore [-y] [-r] FILE   (-y: don't ask, -r: reboot when done)
]]

local function die(msg, code)
    io.stderr:write("backup: ", msg, "\n")
    os.exit(code or 1)
end

if not users.is_root() then die(_("must be root (try sudo backup)")) end

local META = "nilka-backup"
local SOURCES = {"/etc", "/home", "/usr", "/var/lib/pkg"}

-- Простори prefs ОС (як у reset): без системних ESP-IDF (з '.'), phy, misc
local function ours(ns)
    return not ns:find(".", 1, true) and ns ~= "phy" and ns ~= "misc"
end

local function backup_dir()
    return (fs.is_dir("/sd") and fs.info("/sd")) and "/sd/backup" or "/flash/backup"
end

local function quote(s) return "'" .. tostring(s):gsub("'", "'\\''") .. "'" end

local function sh(cmd)
    local ok, _w, code = os.execute(cmd)
    return ok, code
end

local function write_file(p, s)
    local f, err = io.open(p, "wb")
    if not f then return nil, err end
    f:write(s)
    return f:close()
end

local function read_file(p)
    local f = io.open(p, "rb")
    if not f then return nil end
    local s = f:read("a")
    f:close()
    return s
end

-- Дані з архіву — лише таблиця, без коду (load з порожнім оточенням)
local function load_data(p)
    local s = read_file(p)
    if not s then return nil end
    local f = load(s, "=" .. p, "t", {})
    if not f then return nil end
    local ok, v = pcall(f)
    return ok and type(v) == "table" and v or nil
end

-- Тимчасові файли (prefs.lua з паролями WiFi) — у папці копій, яку читає лише root (/tmp — для всіх)
local function tmpdir()
    local base = backup_dir()
    fs.mkdir(base)
    local d = string.format("%s/.tmp-%d", base, sys.millis())
    fs.remove_all(d)
    fs.mkdir(d)
    return d
end

local function size_text(n)
    if n >= 1024 * 1024 then return string.format("%.1f MB", n / 1048576) end
    return string.format("%d KB", (n + 1023) // 1024)
end

-- ---------------------------------------------------------------- create

local function create(file)
    if not file then
        local dir = backup_dir()
        fs.mkdir(dir)
        -- Час ще не синхронізовано (1970) — без дати, з номером
        local stamp = os.time() > 1600000000 and os.date("%Y%m%d-%H%M") or nil
        if not stamp then
            local n = 1
            while fs.exists(string.format("%s/nilka-%s-%d.zip", dir, wifi.hostname(), n)) do n = n + 1 end
            stamp = tostring(n)
        end
        file = string.format("%s/nilka-%s-%s.zip", dir, wifi.hostname(), stamp)
    end
    file = fs.path(file)
    local t = tmpdir()
    fs.mkdir(t .. "/" .. META)
    local rows = {}
    for _i, p in ipairs(prefs.list()) do
        if ours(p.ns) then rows[#rows + 1] = string.format("{%q, %q, %q},", p.ns, p.key, p.value) end
    end
    write_file(t .. "/" .. META .. "/prefs.lua", "return {\n" .. table.concat(rows, "\n") .. "\n}\n")
    local info = sys.info()
    write_file(t .. "/" .. META .. "/info.lua", string.format(
        "return {format = 1, version = %q, board = %q, host = %q, date = %q}\n",
        sys.version(), info.board or "", wifi.hostname(), os.date("%Y-%m-%d %H:%M")))
    local args = {}
    for _i, s in ipairs(SOURCES) do
        if fs.exists(s) then args[#args + 1] = quote(s) end
    end
    print(_("Creating %s ...", file))
    local ok = sh("cd " .. quote(t) .. " && zip -r -q " .. quote(file) .. " " .. META .. " " .. table.concat(args, " "))
    fs.remove_all(t)
    if not fs.exists(file) then die(_("can't create %s", file)) end
    print(_("Done: %s (%s)", file, size_text(fs.size(file) or 0)))
    if not ok then print(_("Some files were skipped (see above)")) end
end

-- ---------------------------------------------------------------- list

local function list()
    local any = false
    for _i, dir in ipairs({"/sd/backup", "/flash/backup"}) do
        for _j, e in ipairs(fs.list(dir) or {}) do
            if not e.dir and e.name:lower():match("%.zip$") then
                print(string.format("%-48s %10s", dir .. "/" .. e.name, size_text(e.size)))
                any = true
            end
        end
    end
    if not any then print(_("No backups")) end
end

-- ---------------------------------------------------------------- restore

-- Архів усередині того, що стирає скидання (/home, /etc, /var, /usr, /tmp — і їхні справжні папки)? Тоді спершу
-- копія в корінь тому
local function in_system_dirs(p)
    for _i, top in ipairs({"home", "etc", "var", "usr", "tmp"}) do
        for _j, pre in ipairs({"/", "/sd/", "/flash/"}) do
            local d = pre .. top
            if p:lower() == d or p:lower():sub(1, #d + 1) == d .. "/" then return true end
        end
    end
    return false
end

local function copy(src, dst)
    local i = io.open(src, "rb")
    if not i then return false end
    local o = io.open(dst, "wb")
    if not o then i:close() return false end
    while true do
        local b = i:read(32768)
        if not b then break end
        o:write(b)
    end
    i:close()
    return o:close()
end

local function restore(file, yes, reboot)
    file = fs.path(file)
    if not fs.exists(file) then die(_("%s: no such file", file)) end
    local t = tmpdir()
    sh("unzip -q -o -d " .. quote(t) .. " " .. quote(file) .. " " .. META)
    local info = load_data(t .. "/" .. META .. "/info.lua")
    local saved = load_data(t .. "/" .. META .. "/prefs.lua")
    fs.remove_all(t)
    if not info or not saved then die(_("%s is not a nilka backup", file)) end
    print(_("Backup: %s, %s, nilka %s", tostring(info.host), tostring(info.date), tostring(info.version)))
    if not yes then
        io.write(_("Everything on the device (apps, users, /home) will be replaced. Type yes: "))
        if io.read("l") ~= "yes" then
            print(_("Cancelled"))
            os.exit(1)
        end
    end
    local src, moved = file, false
    if in_system_dirs(file) then
        src = (fs.info("/sd") and "/sd" or "/flash") .. "/.nilka-restore.zip"
        if not copy(file, src) then die(_("can't copy %s", file)) end
        moved = true
    end
    if not sh("reset -y > /dev/null") then
        if moved then fs.remove(src) end
        die(_("reset failed"))
    end
    -- Лише etc/ home/ usr/ var/ з архіву — нічого поза ними
    local ok = sh("unzip -q -o -d / " .. quote(src) .. " etc home usr var")
    for _i, row in ipairs(saved) do
        if type(row) == "table" and type(row[1]) == "string" and ours(row[1]) then
            prefs.set(row[1], tostring(row[2]), tostring(row[3]))
        end
    end
    if moved then fs.remove(src) end
    sys.log("[backup] restored from " .. file)
    if not ok then print(_("Some files were not restored (see above)")) end
    if reboot then
        print(_("Done, rebooting"))
        sys.sleep(300)
        sys.reboot()
    else
        print(_("Done; reboot to apply"))
    end
end

-- ---------------------------------------------------------------- аргументи

local cmd = arg[1]
if cmd == "-h" or cmd == "--help" then
    io.write(USAGE)
elseif cmd == nil or cmd == "create" then
    if arg[3] then die(USAGE, 2) end
    create(arg[2])
elseif cmd == "list" then
    list()
elseif cmd == "restore" then
    local yes, reboot, file = false, false, nil
    for i = 2, #arg do
        local a = arg[i]
        if a == "-y" or a == "--yes" then yes = true
        elseif a == "-r" or a == "--reboot" then reboot = true
        elseif a:sub(1, 1) == "-" or file then die(USAGE, 2)
        else file = a end
    end
    if not file then die(USAGE, 2) end
    restore(file, yes, reboot)
elseif not arg[2] and cmd:sub(1, 1) ~= "-" then
    create(cmd) -- backup FILE
else
    die(USAGE, 2)
end
