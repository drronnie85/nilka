-- @name    Settings
-- @desc    Connections, look, screen and sound, controls, apps, device
-- @author  nilka
-- @icon    settings
-- Усі налаштування ОС. Дерево — файли (як робочий стіл): /rom/share/settings (системне) + /usr/share/settings (пакети),
-- однаковий шлях в обох — одна тека.
--   тека        — підменю; .menu — `return {name = _("..."), icon = "..."}`, .order — ключі пунктів по одному на рядок
--                 (не згадані — за ними, за абеткою; ключ — ім'я файла без розширення)
--   NAME.link   — ярлик застосунку (рядок 1 — скрипт, 2 — аргументи); назва й іконка — з маніфесту
--   NAME.lua    — пункт: повертає {icon, name, value(), open(m, i), admin, visible(), slider(), change(m, i, v),
--                 interval, tick(m), done()}; admin — open від root (ui.require_admin)
-- Пункти виконуються в середовищі цього скрипта (той самий _() і словник lang/) + помічники app, admin, onoff,
-- size_text, repo_has, info. Розділи — за наміром: Зв'язок, Застосунки, Екран і звук, Керування, Пристрій, Розробнику.
-- Корінь позначено (m.settings): жест «налаштування» повертає до нього.
-- Аргумент — шлях у дереві ("device/language", "look/theme"): одразу туди (після зміни мови / теми скрипт — заново).

nilka.need_gui() -- графічний: з оболонки — помилка

local ROOTS = {"/rom/share/settings", "/usr/share/settings"}

local env = setmetatable({info = sys.info()}, {__index = _ENV})

function env.app(name, ...)
  local args = {...}
  return function() ui.launch("/rom/apps/" .. name .. "/" .. name .. ".lua", table.unpack(args)) end
end

-- Пункт для адміністратора: fn виконується від root (не той пароль / скасували — нічого)
function env.admin(fn)
  return function(...) ui.require_admin(fn, ...) end
end

function env.size_text(n)
  if n >= 1024 * 1024 * 1024 then return string.format("%.1f GB", n / (1024 * 1024 * 1024)) end
  if n >= 1024 * 1024 then return string.format("%.1f MB", n / (1024 * 1024)) end
  return string.format("%d KB", n // 1024)
end

function env.onoff(b) return b and _("on") or _("off") end

-- Чи є в репозиторіях невстановлені пакети типу kind (або списків ще немає: невідомо)
function env.repo_has(kind)
  local f = io.popen("pkg avail 2>/dev/null")
  local known, left = false, false
  for line in (f:read("a") or ""):gmatch("[^\r\n]+") do -- name version title desc installed missing kind
    local c = {}
    for v in (line .. "\t"):gmatch("([^\t]*)\t") do c[#c + 1] = v end
    if c[7] then
      known = true
      if c[7] == kind and c[5] == "" then left = true end
    end
  end
  f:close()
  return left or not known
end

-- ---------------------------------------------------------------- дерево

local function lines(p)
  local t = {}
  local f = io.open(p, "r")
  if not f then return t end
  for l in f:lines() do
    l = l:gsub("%s+$", "")
    if l ~= "" then t[#t + 1] = l end
  end
  f:close()
  return t
end

local function run(p)
  local fn, err = loadfile(p, "t", env)
  if not fn then print(err) return nil end
  local ok, r = pcall(fn)
  if not ok then print(p .. ": " .. tostring(r)) return nil end
  return type(r) == "table" and r or nil
end

local function join(rel, name) return rel == "" and name or rel .. "/" .. name end
local function under(root, rel) return rel == "" and root or root .. "/" .. rel end

-- Пункти теки rel з усіх коренів: {key, kind = "dir" | "lua" | "link", path, rel}, за .order
local function entries(rel)
  local found, order = {}, {}
  for _i, root in ipairs(ROOTS) do
    local d = under(root, rel)
    if fs.is_dir(d) then
      for _j, k in ipairs(lines(d .. "/.order")) do order[#order + 1] = k end
      for _j, e in ipairs(fs.list(d)) do
        local key, kind
        if e.name:sub(1, 1) == "." then
          -- службові
        elseif e.dir then
          key, kind = e.name, "dir"
        elseif e.name:match("%.lua$") then
          key, kind = e.name:sub(1, -5), "lua"
        elseif e.name:match("%.link$") then
          key, kind = e.name:sub(1, -6), "link"
        end
        if key and not found[key] then
          found[key] = {key = key, kind = kind, path = d .. "/" .. e.name, rel = join(rel, key)}
        end
      end
    end
  end
  local out, rest = {}, {}
  for _i, k in ipairs(order) do
    if found[k] then
      out[#out + 1] = found[k]
      found[k] = nil
    end
  end
  for _k, n in pairs(found) do rest[#rest + 1] = n end
  table.sort(rest, function(a, b) return a.key < b.key end)
  for _i, n in ipairs(rest) do out[#out + 1] = n end
  return out
end

-- Назва й іконка теки — з першого .menu
local function dir_meta(rel)
  for _i, root in ipairs(ROOTS) do
    local p = under(root, rel) .. "/.menu"
    if fs.exists(p) then return run(p) or {} end
  end
  return {}
end

local menu

-- Опис пункту (той самий вигляд, що повертає NAME.lua); nil — не показувати
local function spec(n)
  if n.kind == "lua" then return run(n.path) end
  if n.kind == "dir" then
    local meta = dir_meta(n.rel)
    return {icon = meta.icon or "settings", name = meta.name or n.key, open = function(_m, _i, deep) menu(n.rel, deep) end}
  end
  local l = lines(n.path)
  local man = l[1] and sys.manifest(l[1])
  if not man or man.runnable == false then return nil end
  local args = {}
  for a in (l[2] or ""):gmatch("%S+") do args[#args + 1] = a end
  return {icon = man.icon, name = man.title or man.name or n.key, open = function() ui.launch(l[1], table.unpack(args)) end}
end

-- Меню теки rel; deep — решта шляху ({"language"}): відкрити одразу
function menu(rel, deep)
  local m = ui.Menu(rel == "" and _("Settings") or (dir_meta(rel).name or rel))
  if rel == "" then m.settings = true end
  local rows, ticks, dones, interval = {}, {}, {}, nil
  for _i, n in ipairs(entries(rel)) do
    local s = spec(n)
    if s and (not s.visible or s.visible()) then
      local fn = s.open
      if fn and s.admin then fn = env.admin(fn) end
      local i
      if s.slider then
        i = m:slider(s.icon, s.name, s.slider(), s.change)
      else
        local v = s.value and s.value()
        if fn and v ~= nil then i = m:add(s.icon, s.name, v, fn)
        elseif fn then i = m:add(s.icon, s.name, fn)
        else i = m:add(s.icon, s.name, v) end
      end
      rows[#rows + 1] = {i = i, s = s, key = n.key, fn = fn}
      if s.tick then
        ticks[#ticks + 1] = s.tick
        interval = math.min(interval or s.interval or 1000, s.interval or 1000)
      end
      if s.done then dones[#dones + 1] = s.done end
    end
  end
  if #ticks > 0 then
    m.interval = interval
    m.on_tick = function(m) for _i, t in ipairs(ticks) do t(m) end end
  end
  local go -- пункт, до якого веде шлях; «назад» — на ньому ж
  if deep and deep[1] then
    for _i, r in ipairs(rows) do
      if r.key == deep[1] then go = r end
    end
    if go then m:select(go.i) end
  end
  m.on_show = function(m) -- повернулись: значення могли змінитись (тема, гучність, WiFi)
    for _i, r in ipairs(rows) do
      if r.s.value and not r.s.slider then m:set_value(r.i, r.s.value()) end
    end
    if go then
      local r = go
      go = nil
      if r.fn then r.fn(m, r.i, {table.unpack(deep, 2)}) end
    end
  end
  m:show()
  for _i, d in ipairs(dones) do d() end
end

local arg = ...
local deep = {}
for k in (arg or ""):gmatch("[^/]+") do deep[#deep + 1] = k end
menu("", deep)
