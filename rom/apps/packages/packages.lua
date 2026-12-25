-- @name    Packages
-- @desc    Installed packages, repositories, install from file
-- @author  nilka
-- @icon    drive
-- Системний застосунок (Параметри -> Застосунки) — фронт до команди pkg (rom/bin/pkg.lua) і Lua pkg.*:
-- встановлені (сторінка: налаштування, стан, дані, оновити, видалити), «Доступні» (`pkg avail`), «Оновити все»,
-- «Оновити списки», «З файлу» (.zip). `packages.lua install FILE.zip` — одразу спитати й встановити (Files).
-- Зміни — root (ui.require_admin); довгі дії блокують екран до кінця (результат — повідомленням).

nilka.need_gui() -- графічний: з оболонки — помилка

local repo, repo_loaded = {}, false -- пакети репозиторіїв за іменем: {name, version, title, desc, missing = {...}}

-- Команда оболонки від root -> успіх, вивід
local function run(cmd)
  local f = io.popen(cmd .. " 2>&1")
  local out = f:read("a") or ""
  local ok = f:close()
  return ok == true, out
end

local function last_line(s)
  local l = ""
  for line in s:gmatch("[^\r\n]+") do
    if line:match("%S") then l = line end
  end
  return (l:gsub("^pkg: ", ""))
end

-- pkg-команда з паролем root і повідомленнями: progress -> ok_msg | остання помилка
local function pkg_cmd(cmd, progress, ok_msg)
  ui.notify(_(progress), 1500)
  local granted, ok, out = ui.require_admin(run, cmd)
  if not granted then return false end
  ui.notify(ok and _(ok_msg) or (last_line(out) ~= "" and last_line(out) or _("Failed")), ok and 2000 or 5000)
  return ok
end

local function split(s, sep)
  local r, from = {}, 1
  while true do
    local p = s:find(sep, from, true)
    r[#r + 1] = s:sub(from, p and p - 1)
    if not p then return r end
    from = p + 1
  end
end

local function load_repo()
  local _ok, out = run("pkg avail")
  repo = {}
  for line in out:gmatch("[^\r\n]+") do
    local f = split(line, "\t")
    if #f >= 6 and f[1] ~= "" then
      repo[f[1]] = {name = f[1], version = f[2], title = f[3], desc = f[4],
        missing = f[6] ~= "" and split(f[6], ",") or {}, kind = (f[7] and f[7] ~= "") and f[7] or "app",
        permissions = f[8] and f[8] ~= "?" and (f[8] ~= "" and split(f[8], ",") or {}) or nil, root = f[9] or ""}
    end
  end
  repo_loaded = true
end

-- Рядки для питання: чого хоче пакет (perms — імена чи {name=}, nil — невідомо); cur — встановлений: лише нове
local function wants(perms, root, cur)
  local kinds, have, t = {}, {}, {}
  for _i, k in ipairs(perm.kinds()) do kinds[k.name] = k.title end
  for _i, p in ipairs(cur and cur.permissions or {}) do have[p.name] = true end
  for _i, p in ipairs(perms or {}) do
    local n = type(p) == "table" and p.name or p
    if not have[n] then t[#t + 1] = kinds[n] or n end
  end
  local text = ""
  if root and root ~= "" and not (cur and cur.root) then
    text = "\n" .. _("Full access to the system (root)") .. ": " .. root
  end
  if #t > 0 then text = text .. "\n" .. _(cur and "New permissions" or "Permissions") .. ": " .. table.concat(t, ", ") end
  if not perms then text = text .. "\n" .. _("Permissions") .. ": ?" end
  return text, root ~= nil and root ~= "" and not (cur and cur.root), #t > 0
end

local function title_of(i)
  local m = i.main and sys.manifest(i.main)
  if m and m.name ~= "" then return m.name end
  return i.title ~= "" and i.title or i.name
end

local function newer(i)
  local a = repo[i.name]
  return a and pkg.compare(a.version, i.version) > 0 and a or nil
end

local function sorted_repo()
  local t = {}
  for _n, a in pairs(repo) do t[#t + 1] = a end
  table.sort(t, function(a, b) return a.name < b.name end)
  return t
end

-- Встановити з файлу: спитати (версія проти встановленої, чого бракує на пристрої) -> pkg.install від root
local function install_zip(path)
  local n, err = pkg.info(path)
  if not n then
    ui.notify(err or _("Not a package"), 5000)
    return
  end
  local text = n.title .. " " .. n.version
  if n.desc ~= "" then text = text .. "\n" .. n.desc end
  local q, force = "Install package?", false
  local cur = pkg.info(n.name)
  if cur then
    local c = pkg.compare(n.version, cur.version)
    q = c > 0 and "Upgrade package?" or c == 0 and "Reinstall package?" or "Install older version?"
    force = c <= 0
    text = text .. "\n" .. _("Installed") .. ": " .. cur.version
  end
  local miss = {}
  for _i, r in ipairs(n.requires) do
    if not sys.has(r) then miss[#miss + 1] = r end
  end
  if #miss > 0 then
    force = true -- користувач бачить попередження і вирішує сам
    text = text .. "\n" .. _("Not on this device") .. ": " .. table.concat(miss, ", ")
  end
  local more, root = wants(n.permissions, n.root, cur)
  if not ui.ask(_(q), text .. more, #miss == 0 and not root) then return end
  ui.notify(_("Installing…"), 1500)
  local granted, ok, e = ui.require_admin(pkg.install, path, {force = force, root = root})
  if granted then ui.notify(ok and _("Package installed") or e, ok and 2000 or 5000) end
end

-- Деталі встановленого пакета: опис, версія, автор, вимоги, залежності, папки (тап — Files)
local function details(i, t)
  local m = ui.Menu(t)
  local man = i.main and sys.manifest(i.main)
  local desc = man and man.desc ~= "" and man.desc or i.desc
  if desc ~= "" then m:add("file", _("Description"), function() ui.view_text(t, desc) end) end
  m:add("drive", _("Version"), i.version)
  if i.author ~= "" then m:add("edit", _("Author"), i.author) end
  if #i.requires > 0 then
    local all = true
    for _k, r in ipairs(i.requires) do all = all and sys.has(r) end
    m:add(all and "ok" or "warning", _("Needs"), table.concat(i.requires, " "))
  end
  if #i.depends > 0 then m:add("shuffle", _("Depends"), table.concat(i.depends, ", ")) end
  local need = pkg.needed_by(i.name)
  if #need > 0 then m:add("shuffle", _("Needed by"), table.concat(need, ", ")) end
  local dirs = {}
  if i.app_dir then dirs[#dirs + 1] = i.app_dir end
  for _k, d in ipairs(pkg.data_dirs(i.name)) do dirs[#dirs + 1] = d end
  for _k, d in ipairs(dirs) do
    m:add("folder", d, function() ui.open("folder_ro", d) end)
  end
  m:show()
end

local function remove(name, t)
  local need = pkg.needed_by(name)
  local text = t
  if #need > 0 then text = text .. "\n" .. _("Needed by") .. ": " .. table.concat(need, ", ") end
  if not ui.ask(_("Remove package?"), text, false) then return false end
  local purge = false
  if #pkg.data_dirs(name) > 0 then
    local a = ui.ask(_("Delete app data too?"), _("Settings, state and saved files of the app"), false)
    if a == nil then return false end
    purge = a
  end
  ui.notify(_("Removing…"), 1500)
  local granted, ok, e = ui.require_admin(pkg.remove, name, purge)
  if granted then ui.notify(ok and _("Package removed") or e, ok and 2000 or 5000) end
  return granted and ok
end

-- Сторінка пакета: дії; --- ; деталі
local function page(name)
  local i0 = pkg.info(name)
  local m = ui.Menu(i0 and title_of(i0) or name)
  local function build(m)
    local sel = m:selected()
    m:clear()
    local i = pkg.info(name)
    if not i then return m:close() end
    local t = title_of(i)
    if i.main then
      local man = sys.manifest(i.main)
      if man and man.config > 0 then
        m:add("settings", _("Settings"), function() ui.config(i.main) end)
      end
      -- state і дані — свої в кожного користувача (~/appdata/...), із сервісом — спільні (/var/lib/service)
      m:add("refresh", _("Reset state"), function() require("appconfig").reset_state(i.main, t) end)
      m:add("close", _("Clear data"), function() require("appconfig").clear_data(i.main, t) end)
    end
    local a = newer(i)
    if a then
      m:add("upload", _("Upgrade to"), a.version, function(m)
        local more, root, new = wants(a.permissions or {}, a.root, i)
        if (root or new) and not ui.ask(_("Upgrade package?"), t .. " " .. a.version .. more, not root) then return end
        pkg_cmd("pkg install " .. (root and "--root " or "") .. name, "Upgrading…", "Package upgraded")
        build(m)
      end)
    end
    m:add("trash", _("Remove"), function()
      if remove(name, t) then return true end
    end)
    m:separator()
    m:add("list", _("Details"), function() details(i, t) end)
    if sel and sel <= m:count() then m:select(sel) end
  end
  build(m)
  m.on_show = build
  m:show()
end

-- kind — лише пакети цього типу ("theme" — з Параметри -> Екран і звук -> Тема -> Ще теми)
local MORE = {theme = "More themes", keyboard = "More layouts"}
local function available(kind)
  local m = ui.Menu(_(MORE[kind] or "Available"))
  local function build(m)
    m:clear()
    local any = false
    for _k, a in ipairs(sorted_repo()) do
      if not pkg.info(a.name) and (not kind or a.kind == kind) then
        any = true
        m:add(#a.missing == 0 and "download" or "warning", a.title ~= "" and a.title or a.name, a.version, function(m)
          local text = (a.title ~= "" and a.title or a.name) .. " " .. a.version
          if a.desc ~= "" then text = text .. "\n" .. a.desc end
          if #a.missing > 0 then
            text = text .. "\n" .. _("Not on this device") .. ": " .. table.concat(a.missing, ", ")
          end
          local more, root = wants(a.permissions, a.root)
          if ui.ask(_("Install package?"), text .. more, #a.missing == 0 and not root) then
            pkg_cmd("pkg install " .. (root and "--root " or "") .. (#a.missing > 0 and "-f " or "") .. a.name, "Installing…", "Package installed")
            build(m)
          end
        end)
      end
    end
    if not any then m:add("ok", _("All installed")) end
  end
  build(m)
  m:show()
end

local function main(cmd, arg)
  if cmd == "install" and arg then return install_zip(arg) end
  if cmd == "themes" or cmd == "keyboards" then
    load_repo()
    return available(cmd:sub(1, -2))
  end
  local m = ui.Menu(_("Packages"))
  local function build(m)
    local sel = m:selected()
    m:clear()
    local list = pkg.list()
    table.sort(list, function(a, b) return a.name < b.name end)
    local upgrades, missing = 0, 0
    for _k, i in ipairs(list) do
      local a = newer(i)
      if a then upgrades = upgrades + 1 end
      m:add("drive", title_of(i), a and (i.version .. " > " .. a.version) or i.version, function() page(i.name) end)
    end
    if #list == 0 then m:add("list", _("No packages")) end
    for _k, a in ipairs(sorted_repo()) do
      if not pkg.info(a.name) then missing = missing + 1 end
    end
    if upgrades > 0 then
      m:add("upload", _("Upgrade all"), tostring(upgrades), function(m)
        -- Нові версії, що просять більше, — спершу показати (кому потрібен root — оновлюється зі своєї сторінки)
        local text = ""
        for _k, i in ipairs(pkg.list()) do
          local a = newer(i)
          if a then
            local more, _r, new = wants(a.permissions or {}, a.root, pkg.info(i.name))
            if _r or new then text = text .. "\n" .. title_of(i) .. more end
          end
        end
        if text ~= "" and not ui.ask(_("Upgrade all"), text:sub(2), false) then return end
        pkg_cmd("pkg upgrade", "Upgrading…", "Packages upgraded")
        load_repo()
        build(m)
      end)
    end
    if repo_loaded then
      m:add("download", _("Available"), tostring(missing), function() available() end)
    else
      m:add("download", _("Loading…"))
    end
    m:add("refresh", _("Update lists"), function(m)
      pkg_cmd("pkg update", "Updating…", "Lists updated")
      load_repo()
      build(m)
    end)
    m:add("plus", _("From file"), function(m)
      local p = ui.pick_file(_("Package"), nil, {"zip"})
      if p then
        install_zip(p)
        build(m)
      end
    end)
    if sel and sel <= m:count() then m:select(sel) end
  end
  build(m)
  m.on_show = build
  m.interval = 100
  m.on_tick = function(m) -- список репозиторіїв — після показу (перший раз завантажує індекси)
    m.on_tick = nil
    load_repo()
    build(m)
  end
  m:show()
end

main(...)
