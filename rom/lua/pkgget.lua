-- pkgget — pkg update / install / upgrade (rom/bin/pkg.lua): індекси, завантаження, дозволи, встановлення.
local getopt = require("getopt")
local repo = require("pkgrepo")
local cacheFile, missingHw = repo.cache, repo.missing_hw
local M = {}

local function isZip(s)
    return s:lower():sub(-4) == ".zip"
end

local function update(quiet)
    fs.mkdir("/var"); fs.mkdir("/var/lib"); fs.mkdir("/var/lib/pkg"); fs.mkdir(repo.LISTS)
    local okAll = true
    for _i, url in ipairs(repo.sources()) do
        local file = cacheFile(url)
        local tmp = file .. ".new"
        local r = http.execute{url = url .. "/index.lua", file = tmp}
        if r and r.code == 200 then
            os.remove(file)
            os.rename(tmp, file)
            local n = repo.count(url)
            if n then
                if not quiet then print(string.format("%s: %d packages", url, n)) end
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

-- Найновіший запис пакета в репозиторіях (з полем url) | nil
local function find(name)
    local best
    repo.each(function(p, url)
        p.url = url .. "/" .. p.file
        best = p
    end, function(n, v) return n == name and (not best or pkg.compare(v, best.version) > 0) end)
    return best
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
    collectgarbage()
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
    collectgarbage() -- install.lua виконується в окремому стані: без PSRAM йому потрібне все вільне
    return pkg.install(file, {force = opts.force, nodeps = opts.nodeps, root = root, source = index and index.url})
end

-- Встановити з репозиторію разом із залежностями (seen — від циклів)
local function installNamed(name, opts, seen, depth)
    seen = seen or {}
    if seen[name] then return true end
    seen[name] = true
    local p = find(name)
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
                    local ap = find(dn)
                    if not ap then return nil, name .. ": needs " .. tostring(d) .. ", not in repositories" end
                    if not pkg.satisfies(ap.version, op, v) then
                        return nil, name .. ": needs " .. tostring(d) .. ", repositories have " .. ap.version
                    end
                    print((have and "Upgrading " or "Installing ") .. dn .. " (needed by " .. name .. ")")
                    local ok, err = installNamed(dn, {root = opts.root}, seen, (depth or 0) + 1)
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

M.ensure = function() repo.ensure(update) end

function M.update(rest)
    getopt(rest, {usage = "pkg update", max = 0})
    if not update(false) then os.exit(1) end
end

function M.install(rest)
    local opts, files = getopt(rest, {
        usage = "pkg install [-f] [--nodeps] [--root] NAME|FILE.zip...",
        {"f", "force", "install the same or an older version, or without the hardware it requires"},
        {nil, "nodeps", "don't check dependencies"},
        {nil, "root", "let services of the package run as root if it asks"},
        min = 1,
    })
    local failed = false
    local ready = false
    for _i, f in ipairs(files) do
        local ok, err
        if isZip(f) or fs.exists(f) then
            ok, err = installFile(f, opts)
        else
            if not ready then repo.ensure(update) end
            ready = true
            ok, err = installNamed(f, opts)
        end
        if not ok then
            io.stderr:write("pkg: ", err, "\n")
            failed = true
        end
    end
    if failed then os.exit(1) end
end

function M.upgrade(rest)
    local o, names = getopt(rest, {usage = "pkg upgrade [--root] [NAME...]",
        {nil, "root", "let services run as root if a new version asks"}})
    update(true)
    if #names == 0 then
        for _i, i in ipairs(pkg.list()) do names[#names + 1] = i.name end
    end
    local failed, done = false, 0
    for _i, n in ipairs(names) do
        local cur, p = pkg.info(n), find(n)
        if not cur then
            io.stderr:write("pkg: ", n, ": not installed\n")
            failed = true
        elseif p and pkg.compare(p.version, cur.version) > 0 then
            local ok, err = installNamed(n, {root = o.root})
            if ok then done = done + 1 else
                io.stderr:write("pkg: ", err, "\n")
                failed = true
            end
        end
    end
    if done == 0 and not failed then print("all packages are up to date") end
    if failed then os.exit(1) end
end

return M
