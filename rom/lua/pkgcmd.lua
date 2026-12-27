-- pkgcmd — pkg list / search / avail / info / files / owner / remove / purge / autoremove / source (rom/bin/pkg.lua).
local getopt = require("getopt")
local repo = require("pkgrepo")
local tr, missingHw = repo.tr, repo.missing_hw
local M = {}

local function die(msg, code)
    io.stderr:write("pkg: ", msg, "\n")
    os.exit(code or 1)
end

local function isZip(s)
    return s:lower():sub(-4) == ".zip"
end

-- Пакети репозиторіїв за абеткою: show(запис) -> рядок | nil; у пам'яті — лише рядки. Індексу немає — спершу завантажити
local function available(show)
    repo.ensure(function() require("pkgget").ensure() end)
    local version, text, names = {}, {}, {}
    repo.each(function(p)
        if not version[p.name] then names[#names + 1] = p.name end
        version[p.name], text[p.name] = p.version, show(p) or false
    end, function(n, v) return not version[n] or pkg.compare(v, version[n]) > 0 end)
    table.sort(names)
    local out = {}
    for _i, n in ipairs(names) do
        if text[n] then out[#out + 1] = text[n] end
    end
    return out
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

function M.list()
    local all = pkg.list()
    for _i, i in ipairs(all) do
        print(string.format("%-16s %-10s %s", i.name, i.version, i.title))
    end
    if #all == 0 then print("no packages") end
end

function M.search(rest)
    local _o, a = getopt(rest, {usage = "pkg search [WORD]", max = 1})
    local word = a[1] and a[1]:lower()
    local list = available(function(p)
        local title, desc = tr(p.title), tr(p.desc)
        if word and not (p.name .. " " .. title .. " " .. desc):lower():find(word, 1, true) then return nil end
        local cur = pkg.info(p.name)
        local miss = missingHw(p)
        local mark = cur and (pkg.compare(p.version, cur.version) > 0 and "[u]" or "[i]") or #miss > 0 and "[-]" or "   "
        return string.format("%s %-14s %-8s %s", mark, p.name, p.version, title ~= "" and title or p.name)
            .. (desc ~= "" and "\n      " .. desc or "") .. (#miss > 0 and "\n      needs " .. table.concat(miss, ", ") or "")
    end)
    for _i, s in ipairs(list) do print(s) end
    print(#list == 0 and "nothing found" or "([i] installed, [u] upgrade available, [-] not for this device)")
end

function M.avail(rest)
    -- Для програм: NAME \t VERSION \t TITLE \t DESC \t INSTALLED \t MISSING (через кому)
    -- \t KIND (app | theme | lib ... з index.lua; немає — app) \t PERMISSIONS (через кому; "?" — індекс не каже) \t ROOT
    getopt(rest, {usage = "pkg avail", max = 0})
    local function clean(v) return (tostring(v or ""):gsub("[\t\r\n]", " ")) end
    local list = available(function(p)
        local cur = pkg.info(p.name)
        return table.concat({clean(p.name), clean(p.version), clean(tr(p.title)), clean(tr(p.desc)),
            cur and clean(cur.version) or "", table.concat(missingHw(p), ","), clean(p.kind or "app"),
            type(p.permissions) == "table" and clean(table.concat(p.permissions, ",")) or "?", clean(tr(p.root))}, "\t")
    end)
    for _i, s in ipairs(list) do print(s) end
end

function M.source(rest)
    local sub = rest[1]
    if sub == nil or sub == "list" then
        for _i, u in ipairs(repo.sources()) do print(u) end
        if not fs.exists(repo.SOURCES) then print("(default; " .. repo.SOURCES .. " not created yet)") end
    elseif (sub == "add" or sub == "rm" or sub == "remove") and rest[2] and not rest[3] then
        local url = rest[2]:gsub("/+$", "")
        if sub == "add" and not url:match("^https?://") then die("URL must start with http:// or https://", 2) end
        local list, found = {}, false
        for _i, u in ipairs(repo.sources()) do
            if u == url then found = true end
            if not (sub ~= "add" and u == url) then list[#list + 1] = u end
        end
        if sub == "add" then
            if found then die(url .. ": already listed") end
            list[#list + 1] = url
        else
            if not found then die(url .. ": not listed") end
            os.remove(repo.cache(url))
        end
        if not repo.save_sources(list) then die("can't write " .. repo.SOURCES) end
        print((sub == "add" and "added " or "removed ") .. url .. (sub == "add" and "; run pkg update" or ""))
    else
        io.stderr:write("usage: pkg sources | pkg source add|rm URL\n")
        os.exit(2)
    end
end

function M.remove(rest, cmd)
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
end
M.purge = M.remove

function M.autoremove(rest)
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
end

function M.info(rest)
    local _o, a = getopt(rest, {usage = "pkg info NAME|FILE.zip", min = 1, max = 1})
    local i, err = pkg.info(a[1])
    if not i and not isZip(a[1]) then -- не встановлено — з індексу репозиторіїв
        local p
        repo.ensure(function() require("pkgget").ensure() end)
        repo.each(function(q, url)
            p = q
            p.url = url .. "/" .. p.file
        end, function(n, v) return n == a[1] and (not p or pkg.compare(v, p.version) > 0) end)
        if p then
            i = {name = p.name, version = p.version, title = tr(p.title), desc = tr(p.desc) or "", author = p.author or "",
                 depends = type(p.depends) == "table" and p.depends or {}, requires = p.requires, source = p.url, permissions = p.permissions, root = tr(p.root)}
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
end

function M.files(rest)
    local _o, a = getopt(rest, {usage = "pkg files NAME", min = 1, max = 1})
    if not pkg.info(a[1]) then die(a[1] .. ": not installed") end
    for _i, r in ipairs(pkg.files(a[1])) do
        local kind = r:sub(1, 1)
        local prefix = kind == "s" and "service " or (kind == "d" or kind == "a") and "dir     " or ""
        print(prefix .. r:sub(3))
    end
end

function M.owner(rest)
    local _o, a = getopt(rest, {usage = "pkg owner PATH", min = 1, max = 1})
    local o = pkg.owner(a[1])
    if not o then die(fs.path(a[1]) .. ": no package") end
    print(o)
end

return M
