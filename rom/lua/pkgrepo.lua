-- pkgrepo — репозиторії пакетів: список, кеш індексів, перегляд індексу по одному пакету.
-- Спільне для pkg (rom/bin), Параметрів -> Застосунки (rom/apps/packages) і рядків «Ще ...» (rom/lua/setting.lua).
--   repo.each(fn [, want]) — fn(p, url) на кожен запис кешованих індексів -> true | false (якогось кешу ще немає);
--     want(name, version, kind, url) — чи розбирати запис (перебрати самі імена — want без true: майже без пам'яті)
--   repo.sources() -> {url, ...};  repo.save_sources(list) -> true | false;  repo.cache(url) -> файл
--   repo.tr(v) — текст мовою системи з {en=, uk=};  repo.missing_hw(p) -> {"screen", ...}
local M = {
  SOURCES = "/etc/pkg/sources.list",
  LISTS = "/var/lib/pkg/lists",
}
local DEFAULT = {"https://raw.githubusercontent.com/drronnie85/nilka_pkgs/main"}

function M.tr(v)
  if type(v) == "table" then return v[nilka.lang] or v.en or "" end
  return v or ""
end

function M.save_sources(list)
  fs.mkdir("/etc/pkg")
  local f = io.open(M.SOURCES, "w")
  if not f then return false end
  f:write("# nilka package repositories: one base URL per line (BASE/index.lua, packages BASE/FILE)\n")
  f:write("# edit by hand or: pkg source add|rm URL; then pkg update\n")
  for _i, u in ipairs(list) do f:write(u, "\n") end
  f:close()
  return true
end

function M.sources()
  local f = io.open(M.SOURCES, "rb")
  if not f then
    -- перший запуск: файл із типовим репозиторієм — щоб було видно, що й де міняти
    pcall(M.save_sources, DEFAULT)
    return {table.unpack(DEFAULT)}
  end
  local out = {}
  for line in f:lines() do
    line = line:match("^%s*(.-)%s*$")
    if line ~= "" and line:sub(1, 1) ~= "#" then out[#out + 1] = (line:gsub("/+$", "")) end
  end
  f:close()
  return out
end

function M.cache(url)
  return M.LISTS .. "/" .. url:gsub("^%a+://", ""):gsub("[^%w%.%-]", "_") .. ".lua"
end

-- Індекс — лише дані: порожнє оточення, без байт-коду
local function data(code)
  local fn = load(code, "=index", "t", {})
  if not fn then return nil end
  local ok, t = pcall(fn)
  return ok and type(t) == "table" and t or nil
end

local function good(p) -- ім'я стає іменем файлу
  return type(p) == "table" and type(p.name) == "string" and type(p.version) == "string"
    and type(p.file) == "string" and not (p.name .. p.version):find("[^%w%._+%-]")
end

local SMALL = sys.info().psram == 0

-- Один індекс -> скільки записів; nil — кешу немає, false — зіпсований
local function scan(url, fn, want)
  local f = io.open(M.cache(url), "rb")
  if not f then return nil end
  -- Індекс від tools/build.py: кожен запис — рядки від "        {" до "        }," — розбираємо по одному,
  -- щоб не тримати всю таблицю (17 КБ тексту — понад 30 КБ пам'яті). Інакше записаний — цілим
  local buf, name, version, kind
  local n, count, bad = 0, 0, false
  for line in f:lines() do
    n = n + 1
    if SMALL and n % 24 == 0 then collectgarbage() end -- самі рядки — теж сміття
    if line:match("^        {\r?$") then
      buf, name, version, kind = {"return {"}, nil, nil, nil
      count = count + 1
    elseif buf and line:match("^        },?\r?$") then
      buf[#buf + 1] = "}"
      if not want or not name or not version or want(name, version, kind or "app", url) then
        local p = data(table.concat(buf, "\n"))
        if good(p) then fn(p, url) else bad = true end
      end
      buf = nil
    elseif buf then
      buf[#buf + 1] = line
      name = name or line:match('^ +name = "([%w%._+%-]+)",')
      version = version or line:match('^ +version = "([%w%._+%-]+)",')
      kind = kind or line:match('^ +kind = "(%w+)",')
    end
  end
  if buf then bad = true end -- обірваний
  if count == 0 then
    f:seek("set", 0)
    local t = data(f:read("a"))
    bad = not (t and type(t.packages) == "table")
    for _j, p in ipairs(not bad and t.packages or {}) do
      count = count + 1
      if good(p) and (not want or want(p.name, p.version, p.kind or "app", url)) then fn(p, url) end
    end
  end
  f:close()
  return not bad and count
end

function M.each(fn, want)
  local all = true
  for _i, url in ipairs(M.sources()) do
    if scan(url, fn, want) == nil then all = false end
  end
  return all
end

-- Скільки пакетів у щойно завантаженому індексі (з перевіркою кожного запису) | nil — зіпсований
function M.count(url)
  return scan(url, function() end) or nil
end

-- Якогось індексу ще немає — update(true)
function M.ensure(update)
  for _i, u in ipairs(M.sources()) do
    if not fs.exists(M.cache(u)) then return update(true) end
  end
end

-- Назва встановленого пакета (pkg.info / pkg.list) — як в інших меню: з маніфесту застосунку
function M.title_of(i)
  local m = i.main and sys.manifest(i.main)
  if m and m.name ~= "" then return m.name end
  return i.title ~= "" and i.title or i.name
end

-- Невиконані вимоги до заліза ({} — усе є)
function M.missing_hw(t)
  local miss = {}
  for _i, r in ipairs(type(t) == "table" and type(t.requires) == "table" and t.requires or {}) do
    if not sys.has(tostring(r)) then miss[#miss + 1] = tostring(r) end
  end
  return miss
end

return M
