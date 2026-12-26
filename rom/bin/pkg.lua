-- @name    pkg
-- @desc    Package manager: install apps from repositories or zip, upgrade, remove
-- @author  nilka
-- @version 1.4

-- Команда оболонки (вбудована /rom/bin). Коди виходу: 0 — готово, 1 — помилка, 2 — неправильні аргументи.
local getopt = require("getopt")

-- Репозиторій — база URL з index.lua (return {packages = {{name, version, title, desc, author, depends, file,
-- size, sha256}, ...}}); пакет — база .. "/" .. file. Список — /etc/pkg/sources.list (рядок — URL, # — коментар;
-- немає файлу — створюється з DEFAULT_SOURCES). Кеш індексів — /var/lib/pkg/lists/.
-- Залежності: depends = {"gps", "uart>=1.1"} — ставляться/оновлюються перед пакетом; видалити пакет, від якого
-- залежать інші, можна лише з -f. Бібліотеки (lib/ архіву) — у pkg.dirs().lib, вона в package.path.
-- Залізо: requires = {"screen", "uart|ext"} (sys.has) — немає — відмова до завантаження (-f — все одно).
-- Дозволи: перед встановленням — що просять скрипти пакета (@permission) і чи хоче він сервісів від root
-- (install.lua root = "навіщо"). На root питає (y), без термінала — лише з --root. В індексі — permissions = {...}, root:
-- архів, що просить більше, ніж сказано в індексі, без термінала не ставиться.
local DEFAULT_SOURCES = {"https://raw.githubusercontent.com/drronnie85/nilka_pkgs/main"}
local SOURCES = "/etc/pkg/sources.list"
local LISTS = "/var/lib/pkg/lists"

local USAGE = [[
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
]]

local function die(msg, code)
    io.stderr:write("pkg: ", msg, "\n")
    os.exit(code or 1)
end

local function isZip(s)
    return s:lower():sub(-4) == ".zip"
end

-- ---------------------------------------------------------------- репозиторії

local function tr(v)
    if type(v) == "table" then return v[nilka.lang] or v.en or "" end
    return v or ""
end

local function readFile(p)
    local f = io.open(p, "rb")
    if not f then return nil end
    local d = f:read("a")
    f:close()
    return d
end

local saveSources

local function sources()
    local text = readFile(SOURCES)
    if not text then
        -- перший запуск: файл із типовим репозиторієм — щоб було видно, що й де міняти
        pcall(saveSources, DEFAULT_SOURCES, true)
        return {table.unpack(DEFAULT_SOURCES)}
    end
    local out = {}
    for line in text:gmatch("[^\r\n]+") do
        line = line:match("^%s*(.-)%s*$")
        if line ~= "" and line:sub(1, 1) ~= "#" then out[#out + 1] = (line:gsub("/+$", "")) end
    end
    return out
end

function saveSources(list, quiet)
    fs.mkdir("/etc/pkg")
    local f = io.open(SOURCES, "w")
    if not f then
        if quiet then return end
        die("can't write " .. SOURCES)
    end
    f:write("# nilka package repositories: one base URL per line (BASE/index.lua, packages BASE/FILE)\n")
    f:write("# edit by hand or: pkg source add|rm URL; then pkg update\n")
    for _i, u in ipairs(list) do f:write(u, "\n") end
    f:close()
end

local function cacheFile(url)
    return LISTS .. "/" .. url:gsub("^%a+://", ""):gsub("[^%w%.%-]", "_") .. ".lua"
end

-- Індекс — лише дані: порожнє оточення, без байт-коду
local function loadIndex(url)
    local text = readFile(cacheFile(url))
    if not text then return nil end
    local fn = load(text, "=" .. url, "t", {})
    if not fn then return nil end
    local ok, t = pcall(fn)
    if not ok or type(t) ~= "table" or type(t.packages) ~= "table" then return nil end
    return t
end

local function update(quiet)
    fs.mkdir("/var"); fs.mkdir("/var/lib"); fs.mkdir("/var/lib/pkg"); fs.mkdir(LISTS)
    local okAll = true
    for _i, url in ipairs(sources()) do
        local file = cacheFile(url)
        local tmp = file .. ".new"
        local r = http.execute{url = url .. "/index.lua", file = tmp}
        if r and r.code == 200 then
            os.remove(file)
            os.rename(tmp, file)
            local idx = loadIndex(url)
            if idx then
                if not quiet then print(string.format("%s: %d packages", url, #idx.packages)) end
            else
                io.stderr:write("pkg: ", url, ": bad index\n")
                okAll = false
            end
        else
            os.remove(tmp)
            io.stderr:write("pkg: ", url, ": ", r and (r.error or ("HTTP " .. tostring(r.code))) or "failed", "\n")
            okAll = false
        end
    end
    return okAll
end

-- Усі пакети репозиторіїв: name -> найновіший запис (з полем url); кешу немає — спершу update
local function available()
    local srcs = sources()
    local missing = false
    for _i, u in ipairs(srcs) do
        if not fs.exists(cacheFile(u)) then missing = true end
    end
    if missing then update(true) end
    local all = {}
    for _i, u in ipairs(srcs) do
        local idx = loadIndex(u)
        for _j, p in ipairs(idx and idx.packages or {}) do
            if type(p) == "table" and type(p.name) == "string" and type(p.version) == "string"
                and type(p.file) == "string" and not (p.name .. p.version):find("[^%w%._+%-]") then -- ім'я стає іменем файлу
                local cur = all[p.name]
                if not cur or pkg.compare(p.version, cur.version) > 0 then
                    p.url = u .. "/" .. p.file
                    p.repo = u
                    all[p.name] = p
                end
            end
        end
    end
    return all
end

local function sortedNames(t)
    local n = {}
    for k in pairs(t) do n[#n + 1] = k end
    table.sort(n)
    return n
end

-- Завантажити пакет у /tmp і перевірити розмір/sha256 -> шлях | nil, помилка
local function download(p)
    local dst = fs.path("/tmp/" .. p.name .. "-" .. p.version .. ".zip")
    print("Downloading " .. p.name .. " " .. p.version .. (p.size and string.format(" (%d KB)", (p.size + 1023) // 1024) or "") .. " ...")
    local r = http.execute{url = p.url, file = dst}
    if not r or r.code ~= 200 then
        os.remove(dst)
        return nil, p.url .. ": " .. (r and (r.error or ("HTTP " .. tostring(r.code))) or "failed")
    end
    if p.size and fs.size(dst) ~= p.size then
        os.remove(dst)
        return nil, p.name .. ": size mismatch"
    end
    if p.sha256 then
        if require("hashsum").file(dst, "sha256") ~= p.sha256:lower() then
            os.remove(dst)
            return nil, p.name .. ": checksum mismatch"
        end
    end
    return dst
end

-- Залежності розбирає й перевіряє ядро (pkg.dep, pkg.satisfies, pkg.needed_by — те саме бачить Параметри -> Застосунки)
local function parseDep(d)
    return pkg.dep(tostring(d))
end

local function depsOf(t)
    return type(t) == "table" and type(t.depends) == "table" and t.depends or {}
end

-- Невиконані вимоги до заліза ({} — усе є)
local function missingHw(t)
    local miss = {}
    if type(t) == "table" and type(t.requires) == "table" then
        for _i, r in ipairs(t.requires) do
            if not sys.has(tostring(r)) then miss[#miss + 1] = tostring(r) end
        end
    end
    return miss
end

-- Можна питати: є і клавіатура, і екран термінала
local function interactive()
    return term.isatty() and term.stdin() == "tty"
end

-- Дозволи, яких немає серед known (список {name=} або імен)
local function newPermissions(list, known)
    local have, out = {}, {}
    for _i, p in ipairs(known or {}) do have[type(p) == "table" and p.name or p] = true end
    for _i, p in ipairs(list or {}) do
        if not have[p.name] then out[#out + 1] = p end
    end
    return out
end

-- Показати, що просить архів, і (root) спитати -> true | nil, помилка; index — запис репозиторію
local function consent(file, opts, index)
    local i, err = pkg.info(file)
    if not i then return nil, err end
    if index and (i.name ~= index.name or i.version ~= index.version) then
        return nil, index.name .. ": the archive is " .. i.name .. " " .. i.version
    end
    if index and type(index.permissions) == "table" and not interactive() then
        local extra = newPermissions(i.permissions, index.permissions)
        if #extra > 0 then
            return nil, i.name .. " asks for more than the repository says: " .. extra[1].name
        end
    end
    local cur = pkg.info(i.name)
    local list = newPermissions(i.permissions, cur and cur.permissions)
    if #list > 0 then
        print(cur and "New permissions:" or "Permissions:")
        for _i, p in ipairs(list) do print(string.format("  %-8s %s", p.name, p.reason)) end
    end
    if i.root and not (cur and cur.root) and not opts.root then
        print("  root     " .. i.root)
        if not interactive() then
            return nil, i.name .. " wants to run services as root: pkg install --root " .. i.name
        end
        io.write("Its services will have full access to the system. Allow? [y/N] ")
        local a = (io.read("l") or ""):lower()
        if a ~= "y" and a ~= "yes" then return nil, "cancelled" end
        return true, nil, true
    end
    return true, nil, opts.root
end

-- Архів: дозволи -> встановлення
local function installFile(file, opts, index)
    local ok, err, root = consent(file, opts, index)
    if not ok then return nil, err end
    return pkg.install(file, {force = opts.force, nodeps = opts.nodeps, root = root, source = index and index.url})
end

-- Встановити з репозиторію разом із залежностями (seen — від циклів)
local function installNamed(name, avail, opts, seen, depth)
    seen = seen or {}
    if seen[name] then return true end
    seen[name] = true
    local p = avail[name]
    if not p then return nil, name .. ": not found in repositories (pkg update?)" end
    local cur = pkg.info(name)
    if cur and not opts.force and pkg.compare(p.version, cur.version) <= 0 then
        if not depth then print(name .. " " .. cur.version .. " is already installed") end
        return true
    end
    local miss = missingHw(p)
    if #miss > 0 and not opts.force then
        return nil, name .. " needs " .. table.concat(miss, ", ") .. " (-f to install anyway)"
    end
    if not opts.nodeps then
        for _i, d in ipairs(depsOf(p)) do
            local dn, op, v = parseDep(d)
            if dn then
                local have = pkg.info(dn)
                if not have or not pkg.satisfies(have.version, op, v) then
                    local ap = avail[dn]
                    if not ap then return nil, name .. ": needs " .. tostring(d) .. ", not in repositories" end
                    if not pkg.satisfies(ap.version, op, v) then
                        return nil, name .. ": needs " .. tostring(d) .. ", repositories have " .. ap.version
                    end
                    print((have and "Upgrading " or "Installing ") .. dn .. " (needed by " .. name .. ")")
                    local ok, err = installNamed(dn, avail, {root = opts.root}, seen, (depth or 0) + 1)
                    if not ok then return nil, err end
                end
            end
        end
    end
    local file, err = download(p)
    if not file then return nil, err end
    local ok, ierr = installFile(file, opts, p)
    os.remove(file)
    if not ok then return nil, ierr end
    return true
end

local function printInfo(i)
    local head = i.name .. " " .. i.version
    if i.title and i.title ~= "" and i.title ~= i.name then head = head .. " - " .. i.title end
    print(head)
    if i.desc ~= "" then print("   " .. i.desc) end
    if i.author ~= "" then print("   Author:  " .. i.author) end
    if i.app_dir then print("   Dir:     " .. i.app_dir) end
    if i.main then print("   Main:    " .. i.main) end
    if #i.depends > 0 then print("   Depends: " .. table.concat(i.depends, " ")) end
    if i.requires and #i.requires > 0 then
        local miss = missingHw(i)
        print("   Requires: " .. table.concat(i.requires, " ") .. (#miss > 0 and ("  (missing: " .. table.concat(miss, ", ") .. ")") or ""))
    end
    if i.permissions and #i.permissions > 0 then
        local t = {}
        for _i, p in ipairs(i.permissions) do t[#t + 1] = type(p) == "table" and p.name or p end
        print("   Permissions: " .. table.concat(t, " "))
    end
    if i.root and i.root ~= "" then print("   Root:    " .. i.root) end
    local need = pkg.needed_by(i.name)
    if #need > 0 then print("   Needed by: " .. table.concat(need, " ")) end
    if i.source then print("   Source:  " .. i.source) end
end

local cmd = arg[1]
local rest = {table.unpack(arg, 2)}
rest[0] = "pkg " .. tostring(cmd)

if cmd == nil then
    io.stderr:write(USAGE)
    os.exit(2)
elseif cmd == "-h" or cmd == "--help" or cmd == "help" then
    io.write(USAGE)

elseif cmd == "list" or cmd == "ls" then
    local all = pkg.list()
    for _i, i in ipairs(all) do
        print(string.format("%-16s %-10s %s", i.name, i.version, i.title))
    end
    if #all == 0 then print("no packages") end

elseif cmd == "install" or cmd == "add" then
    local opts, files = getopt(rest, {
        usage = "pkg install [-f] [--nodeps] [--root] NAME|FILE.zip...",
        {"f", "force", "install the same or an older version, or without the hardware it requires"},
        {nil, "nodeps", "don't check dependencies"},
        {nil, "root", "let services of the package run as root if it asks"},
        min = 1,
    })
    local failed = false
    local avail
    for _i, f in ipairs(files) do
        local ok, err
        if isZip(f) or fs.exists(f) then
            ok, err = installFile(f, opts)
        else
            avail = avail or available()
            ok, err = installNamed(f, avail, opts)
        end
        if not ok then
            io.stderr:write("pkg: ", err, "\n")
            failed = true
        end
    end
    if failed then os.exit(1) end

elseif cmd == "update" then
    getopt(rest, {usage = "pkg update", max = 0})
    if not update(false) then os.exit(1) end

elseif cmd == "search" then
    local _o, a = getopt(rest, {usage = "pkg search [WORD]", max = 1})
    local word = a[1] and a[1]:lower()
    local avail = available()
    local n = 0
    for _i, name in ipairs(sortedNames(avail)) do
        local p = avail[name]
        local title, desc = tr(p.title), tr(p.desc)
        if not word or (name .. " " .. title .. " " .. desc):lower():find(word, 1, true) then
            local cur = pkg.info(name)
            local miss = missingHw(p)
            local mark = cur and (pkg.compare(p.version, cur.version) > 0 and "[u]" or "[i]") or #miss > 0 and "[-]" or "   "
            print(string.format("%s %-14s %-8s %s", mark, name, p.version, title ~= "" and title or name))
            if desc ~= "" then print("      " .. desc) end
            if #miss > 0 then print("      needs " .. table.concat(miss, ", ")) end
            n = n + 1
        end
    end
    if n == 0 then print("nothing found") else print("([i] installed, [u] upgrade available, [-] not for this device)") end

elseif cmd == "avail" then
    -- Для програм (Параметри -> Застосунки): NAME \t VERSION \t TITLE \t DESC \t INSTALLED \t MISSING (через кому)
    -- \t KIND (app | theme | lib ... з index.lua; немає — app) \t PERMISSIONS (через кому; "?" — індекс не каже) \t ROOT
    getopt(rest, {usage = "pkg avail", max = 0})
    local avail = available()
    local function clean(v) return (tostring(v or ""):gsub("[\t\r\n]", " ")) end
    for _i, name in ipairs(sortedNames(avail)) do
        local p = avail[name]
        local cur = pkg.info(name)
        print(table.concat({clean(name), clean(p.version), clean(tr(p.title)), clean(tr(p.desc)),
            cur and clean(cur.version) or "", table.concat(missingHw(p), ","), clean(p.kind or "app"),
            type(p.permissions) == "table" and clean(table.concat(p.permissions, ",")) or "?", clean(tr(p.root))}, "\t"))
    end

elseif cmd == "upgrade" then
    local o, names = getopt(rest, {usage = "pkg upgrade [--root] [NAME...]",
        {nil, "root", "let services run as root if a new version asks"}})
    update(true)
    local avail = available()
    if #names == 0 then
        for _i, i in ipairs(pkg.list()) do names[#names + 1] = i.name end
    end
    local failed, done = false, 0
    for _i, n in ipairs(names) do
        local cur, p = pkg.info(n), avail[n]
        if not cur then
            io.stderr:write("pkg: ", n, ": not installed\n")
            failed = true
        elseif p and pkg.compare(p.version, cur.version) > 0 then
            local ok, err = installNamed(n, avail, {root = o.root})
            if ok then done = done + 1 else
                io.stderr:write("pkg: ", err, "\n")
                failed = true
            end
        end
    end
    if done == 0 and not failed then print("all packages are up to date") end
    if failed then os.exit(1) end

elseif cmd == "sources" or cmd == "source" then
    local sub = rest[1]
    if sub == nil or sub == "list" then
        for _i, u in ipairs(sources()) do print(u) end
        if not fs.exists(SOURCES) then print("(default; " .. SOURCES .. " not created yet)") end
    elseif (sub == "add" or sub == "rm" or sub == "remove") and rest[2] and not rest[3] then
        local url = rest[2]:gsub("/+$", "")
        if sub == "add" and not url:match("^https?://") then die("URL must start with http:// or https://", 2) end
        local list, found = {}, false
        for _i, u in ipairs(sources()) do
            if u == url then found = true end
            if not (sub ~= "add" and u == url) then list[#list + 1] = u end
        end
        if sub == "add" then
            if found then die(url .. ": already listed") end
            list[#list + 1] = url
        else
            if not found then die(url .. ": not listed") end
            os.remove(cacheFile(url))
        end
        saveSources(list)
        print((sub == "add" and "added " or "removed ") .. url .. (sub == "add" and "; run pkg update" or ""))
    else
        io.stderr:write("usage: pkg sources | pkg source add|rm URL\n")
        os.exit(2)
    end

elseif cmd == "remove" or cmd == "rm" or cmd == "purge" then
    local o, names = getopt(rest, {usage = "pkg " .. cmd .. " [-f] NAME...", min = 1,
        {"f", "force", "remove even if other packages depend on it"}})
    local failed, removedAny = false, false
    local removing = {}
    for _i, n in ipairs(names) do removing[n] = true end
    for _i, n in ipairs(names) do
        local need = {}
        for _j, other in ipairs(pkg.needed_by(n)) do
            if not removing[other] then need[#need + 1] = other end
        end
        local ok, err
        if #need > 0 and not o.force then
            ok, err = nil, n .. ": needed by " .. table.concat(need, ", ") .. " (-f to remove anyway)"
        else
            ok, err = pkg.remove(n, cmd == "purge")
            removedAny = removedAny or ok
        end
        if not ok then
            io.stderr:write("pkg: ", err, "\n")
            failed = true
        end
    end
    if cmd ~= "purge" and removedAny then print("(app data kept; pkg purge NAME — delete it too)") end
    if failed then os.exit(1) end

elseif cmd == "autoremove" then
    getopt(rest, {usage = "pkg autoremove", max = 0})
    -- бібліотеки (без застосунку й команд), від яких ніхто не залежить; по колу — ланцюжки gps -> uart
    local n = 0
    repeat
        local list, removed = pkg.list(), false
        local lib, man = pkg.dirs().lib .. "/", pkg.dirs().man .. "/"
        for _i, p in ipairs(list) do
            if #pkg.needed_by(p.name) == 0 and not p.app_dir then
                local onlyLib, hasLib = true, false -- сторінки man бібліотеці не завада
                for _j, r in ipairs(pkg.files(p.name)) do
                    if r:sub(1, 1) == "f" then
                        if r:sub(3, 2 + #lib) == lib then
                            hasLib = true
                        elseif r:sub(3, 2 + #man) ~= man then
                            onlyLib = false
                        end
                    end
                    if r:sub(1, 1) == "s" then onlyLib = false end
                end
                if onlyLib and hasLib and pkg.remove(p.name, false) then
                    n, removed = n + 1, true
                end
            end
        end
    until not removed
    if n == 0 then print("nothing to remove") end

elseif cmd == "info" or cmd == "show" then
    local _o, a = getopt(rest, {usage = "pkg info NAME|FILE.zip", min = 1, max = 1})
    local i, err = pkg.info(a[1])
    if not i and not isZip(a[1]) then -- не встановлено — з індексу репозиторіїв
        local p = available()[a[1]]
        if p then
            i = {name = p.name, version = p.version, title = tr(p.title), desc = tr(p.desc) or "", author = p.author or "",
                 depends = depsOf(p), requires = p.requires, source = p.url, permissions = p.permissions, root = tr(p.root)}
            print("(not installed)")
        end
    end
    if not i then die(err) end
    printInfo(i)
    if isZip(a[1]) then
        local cur = pkg.info(i.name)
        if cur then print("   Installed: " .. cur.version) end
    else
        for _i, d in ipairs(pkg.data_dirs(a[1])) do print("   Data:    " .. d) end
    end

elseif cmd == "files" then
    local _o, a = getopt(rest, {usage = "pkg files NAME", min = 1, max = 1})
    if not pkg.info(a[1]) then die(a[1] .. ": not installed") end
    for _i, r in ipairs(pkg.files(a[1])) do
        local kind = r:sub(1, 1)
        local prefix = kind == "s" and "service " or (kind == "d" or kind == "a") and "dir     " or ""
        print(prefix .. r:sub(3))
    end

elseif cmd == "owner" then
    local _o, a = getopt(rest, {usage = "pkg owner PATH", min = 1, max = 1})
    local o = pkg.owner(a[1])
    if not o then die(fs.path(a[1]) .. ": no package") end
    print(o)

else
    io.stderr:write("pkg: unknown command ", cmd, "\n", USAGE)
    os.exit(2)
end
