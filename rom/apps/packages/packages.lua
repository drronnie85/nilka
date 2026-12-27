-- @name    Packages
-- @desc    Installed packages, repositories, install from file
-- @author  nilka
-- @icon    drive
-- Системний застосунок (Параметри -> Застосунки) — фронт до команди pkg (rom/bin/pkg.lua) і Lua pkg.*:
-- встановлені (сторінка: налаштування, стан, дані, оновити, видалити), «Доступні» (`pkg avail`), «Оновити все»,
-- «Оновити списки», «З файлу» (.zip). `packages.lua install FILE.zip` — одразу спитати й встановити (Files).
-- Зміни — root (ui.require_admin); довгі дії блокують екран до кінця (результат — повідомленням).

nilka.need_gui() -- графічний: з оболонки — помилка

local repo = require("pkgrepo")
local loaded = false -- індекси вже переглянуто:
local up, missing = {}, 0 -- новіші версії встановлених (ім'я -> запис індексу), скільки ще не встановлено
local SMALL = sys.info().psram == 0 -- без PSRAM: «Доступні» — частинами, індекс завантажує лише «Оновити списки»
local PAGE = SMALL and 8 or math.huge
local title_of = repo.title_of

local function act() return require("pkgpage") end -- дії — коли знадобились

-- Найновіші версії з усіх репозиторіїв: ім'я -> версія, ім'я -> url; kind — лише такі пакети
local function newest(kind)
  local best, from = {}, {}
  local function look()
    return repo.each(function() end, function(name, version, k, url)
      if (not kind or k == kind) and (not best[name] or pkg.compare(version, best[name]) > 0) then
        best[name], from[name] = version, url
      end
    end)
  end
  if not look() and not SMALL then -- індексу ще немає: pkg його завантажить
    act().run("pkg avail >/dev/null")
    look()
  end
  return best, from
end

-- Записи індексу для імен names (ім'я -> true) — лише потрібні поля; brief — тільки для списку (опис — коли натиснули)
local function entries(names, best, from, brief)
  local r = {}
  repo.each(function(p)
    r[p.name] = brief and {title = repo.tr(p.title), missing = #repo.missing_hw(p) > 0} or {name = p.name, version = p.version, title = repo.tr(p.title), desc = repo.tr(p.desc),
      missing = repo.missing_hw(p), permissions = type(p.permissions) == "table" and p.permissions or nil, root = repo.tr(p.root)}
  end, function(name, version, _k, url)
    return names[name] and from[name] == url and best[name] == version
  end)
  return r
end

local function load_repo()
  local best, from = newest()
  local want = {}
  missing = 0
  for name, version in pairs(best) do
    local cur = pkg.info(name)
    if not cur then missing = missing + 1
    elseif pkg.compare(version, cur.version) > 0 then want[name] = true end
  end
  up = next(want) and entries(want, best, from) or {}
  loaded = true
  best, from = nil, nil
  if SMALL then collectgarbage() end
end

-- kind — лише пакети цього типу ("theme" — з Параметри -> Екран і звук -> Тема -> Ще теми)
local MORE = {theme = "More themes", keyboard = "More layouts"}
local function available(kind)
  local best, from = newest(kind)
  local names = {}
  for name in pairs(best) do names[#names + 1] = name end
  table.sort(names)
  local m = ui.Menu(_(MORE[kind] or "Available"))
  act().back = {kind and kind .. "s" or "avail"}
  local first = 1 -- перший показаний
  local function build(m)
    m:clear()
    local show, last, more = {}, first - 1, false
    local n = 0
    for k = first, #names do
      if not pkg.info(names[k]) then
        if n >= PAGE then more = true break end
        n, show[names[k]] = n + 1, true
      end
      last = k
    end
    local list = entries(show, best, from, true)
    for k = first, last do
      local name = names[k]
      local a = list[name]
      if a then
        local title = a.title ~= "" and a.title or name
        m:add(a.missing and "warning" or "download", title, best[name], function(m)
          local a = entries({[name] = true}, best, from)[name]
          if not a then return end
          local text = title .. " " .. a.version
          if a.desc ~= "" then text = text .. "\n" .. a.desc end
          if #a.missing > 0 then
            text = text .. "\n" .. _("Not on this device") .. ": " .. table.concat(a.missing, ", ")
          end
          local extra, root = act().wants(a.permissions, a.root)
          if ui.ask(_("Install package?"), text .. extra, #a.missing == 0 and not root) then
            act().cmd("pkg install " .. (root and "--root " or "") .. (#a.missing > 0 and "-f " or "") .. a.name, "Installing…", "Package installed")
            build(m)
          end
        end)
      end
    end
    list = nil
    if SMALL then collectgarbage() end
    if n == 0 and first == 1 then m:add("ok", _("All installed")) end
    if more or first > 1 then
      m:add("list", _("More"), function(m)
        first = more and last + 1 or 1
        build(m)
        m:select(1)
      end)
    end
  end
  build(m)
  m:show()
  act().back = nil
end

local function main(cmd, arg)
  if cmd == "install" and arg then return act().install_zip(arg) end
  if cmd == "themes" or cmd == "keyboards" then
    return available(cmd:sub(1, -2))
  end
  if cmd == "avail" then available() end -- повернулись після встановлення (pkgpage)
  local m = ui.Menu(_("Packages"))
  local function build(m)
    local sel = m:selected()
    m:clear()
    local list = pkg.list()
    table.sort(list, function(a, b) return a.name < b.name end)
    local upgrades = 0
    for _k, i in ipairs(list) do
      local a = up[i.name]
      if a then upgrades = upgrades + 1 end
      m:add("drive", title_of(i), a and (i.version .. " > " .. a.version) or i.version, function()
        act().page(i.name, up[i.name])
        if loaded then load_repo() end
      end)
    end
    if #list == 0 then m:add("list", _("No packages")) end
    if upgrades > 0 then
      m:add("upload", _("Upgrade all"), tostring(upgrades), function(m)
        -- Нові версії, що просять більше, — спершу показати (кому потрібен root — оновлюється зі своєї сторінки)
        local text = ""
        for _k, i in ipairs(pkg.list()) do
          local a = up[i.name]
          if a then
            local more, _r, new = act().wants(a.permissions or {}, a.root, pkg.info(i.name))
            if _r or new then text = text .. "\n" .. title_of(i) .. more end
          end
        end
        if text ~= "" and not ui.ask(_("Upgrade all"), text:sub(2), false) then return end
        act().cmd("pkg upgrade", "Upgrading…", "Packages upgraded")
        load_repo()
        build(m)
      end)
    end
    if loaded then
      m:add("download", _("Available"), tostring(missing), function() available() load_repo() end)
    else
      m:add("download", _("Loading…"))
    end
    m:add("refresh", _("Update lists"), function(m)
      act().cmd("pkg update", "Updating…", "Lists updated")
      load_repo()
      build(m)
    end)
    m:add("plus", _("From file"), function(m)
      local p = ui.pick_file(_("Package"), nil, {"zip"})
      if p then
        act().install_zip(p)
        load_repo()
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
    collectgarbage()
    load_repo()
    build(m)
  end
  m:show()
end

main(...)
