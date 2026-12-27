-- pkgpage — дії з пакетами для Параметри -> Застосунки (rom/apps/packages): сторінка пакета, встановлення з файлу,
-- питання перед встановленням, команди pkg від root. Окремо від списку: вантажиться, коли справді щось відкрили.
local repo = require("pkgrepo")
local M = {}
local SMALL = sys.info().psram == 0

-- Без PSRAM пам'яті на TLS поруч із цим екраном немає: закритись, виконати команду й відкритись знову — з аргументами M.back
local function alone(cmd, progress, ok_msg)
  if ui.require_admin(ui.run_alone, cmd, _(progress), _(ok_msg), table.unpack(M.back or {})) then os.exit() end
  return false
end

-- Команда оболонки від root -> успіх, вивід
function M.run(cmd)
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
function M.cmd(cmd, progress, ok_msg)
  if SMALL then return alone(cmd, progress, ok_msg) end
  ui.notify(_(progress), 1500)
  local granted, ok, out = ui.require_admin(M.run, cmd)
  if not granted then return false end
  ui.notify(ok and _(ok_msg) or (last_line(out) ~= "" and last_line(out) or _("Failed")), ok and 2000 or 5000)
  return ok
end

-- Рядки для питання: чого хоче пакет (perms — імена чи {name=}, nil — невідомо); cur — встановлений: лише нове
function M.wants(perms, root, cur)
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

-- Встановити з файлу: спитати (версія проти встановленої, чого бракує на пристрої) -> pkg.install від root
function M.install_zip(path)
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
  local more, root = M.wants(n.permissions, n.root, cur)
  if not ui.ask(_(q), text .. more, #miss == 0 and not root) then return end
  if SMALL then
    return alone("pkg install " .. (root and "--root " or "") .. (force and "-f " or "") .. "'" .. path:gsub("'", "'\\''") .. "'",
      "Installing…", "Package installed")
  end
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
function M.page(name, a) -- a — новіша версія з репозиторію
  local i0 = pkg.info(name)
  local m = ui.Menu(i0 and repo.title_of(i0) or name)
  local function build(m)
    local sel = m:selected()
    m:clear()
    local i = pkg.info(name)
    if not i then return m:close() end
    local t = repo.title_of(i)
    if i.main then
      local man = sys.manifest(i.main)
      if man and man.config > 0 then
        m:add("settings", _("Settings"), function() ui.config(i.main) end)
      end
      -- state і дані — свої в кожного користувача (~/appdata/...), із сервісом — спільні (/var/lib/service)
      m:add("refresh", _("Reset state"), function() require("appconfig").reset_state(i.main, t) end)
      m:add("close", _("Clear data"), function() require("appconfig").clear_data(i.main, t) end)
    end
    if a and pkg.compare(a.version, i.version) > 0 then
      m:add("upload", _("Upgrade to"), a.version, function(m)
        local more, root, new = M.wants(a.permissions or {}, a.root, i)
        if (root or new) and not ui.ask(_("Upgrade package?"), t .. " " .. a.version .. more, not root) then return end
        M.cmd("pkg install " .. (root and "--root " or "") .. name, "Upgrading…", "Package upgraded")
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

return M
