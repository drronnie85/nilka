-- appconfig — екрани Lua-застосунку за його маніфестом (@config, @name, @desc...):
--   edit_text(script)   те саме текстом у термінал (ui.config без екрана)
--   edit(script)        налаштування @config: пункт на поле «назва  значення» (bool — перемикач, select — список,
--                       number — ui.pick_number, text/password — ui.input, color — ui.pick_color), зберігається одразу;
--                       довгий тап — підказка (help); «Скинути все»
--   menu(script)        меню застосунку (віджет статусбару): Налаштування (якщо є) | Деталі
--   details(script)     опис, версія, автор, вимоги, папки застосунку й даних (тап — Files)
--   reset_state(script [, title]), clear_data(script [, title]) — з підтвердженням (за замовчуванням «Ні»)
-- Тексти — словником ОС (ui.tr): модуль кличуть і чужі скрипти (ui.config), у них `_` — свій.
-- Блокують скрипт, поки екран відкритий; edit повертає true, якщо щось змінилось.
local M = {}
local tr = ui.tr

-- Застосунок із сервісом: налаштування й дані спільні для пристрою, без sudo — пароль адміністратора
local function read_config(script)
  local v = sys.app_config(script)
  if v then return v end
  local ok, r = ui.require_admin(sys.app_config, script)
  return ok and r or nil
end

local function write_config(script, key, value)
  local v, err = sys.set_app_config(script, key, value)
  if v or err ~= "permission denied" then return v end
  local ok, r = ui.require_admin(sys.set_app_config, script, key, value)
  return ok and r or nil
end

local function with_data(script, fn)
  if fs.app_dir(script):sub(1, 17) ~= "/var/lib/service/" then return fn() end
  local ok, r = ui.require_admin(fn)
  return ok and r or false
end

local TYPE_ICON = {bool = "ok", select = "list", number = "plus", password = "eye_close", color = "tint", pin = "shuffle"}

-- Варіанти select з файлу (from=): {{"значення", "назва" [, {{"значення", "назва"}, ...}]}, ...} — лише дані.
-- Немає файлу або він зіпсований — nil
local function choices(f)
  if f.from and f.tree == nil then
    f.tree = false
    local h = io.open(f.from, "r")
    local code = h and load(h:read("a"), "=" .. f.from, "t", {})
    if h then h:close() end
    local ok, t = pcall(code or error)
    if ok and type(t) == "table" then f.tree = t end
  end
  return f.tree or nil
end

local function display(f, v)
  if f.type == "password" then return v == "" and "-" or "******" end
  if f.type == "pin" and v == "" then return tr("none") end
  if f.type == "bool" then return tr(v == "true" and "on" or "off") end
  if f.type == "number" and f.unit ~= "" then return v .. " " .. f.unit end
  if f.from then
    for _i, g in ipairs(choices(f) or {}) do
      if g[1] == v then return g[2] end
      for _j, o in ipairs(g[3] or {}) do
        if o[1] == v then return o[2] end
      end
    end
  elseif f.type == "select" then
    for k, o in ipairs(f.options) do
      if o == v then return f.option_labels[k] end
    end
  end
  return v == "" and "-" or v
end

-- Піни, що годяться полю: {{name, "підпис", "зайнятий"/"пін старту"/"", пін}, ...}; перелік дозволених — ext.pins()
local function pin_items(f)
  local r = {}
  for _i, p in ipairs(ext and ext.pins(f.need or "") or {}) do
    r[#r + 1] = {p.name, p.label, p.used and tr("busy") or p.strapping and tr("boot pin") or "", p}
  end
  return r
end

-- Іконка застосунку для меню: картинка з @icon (якщо файл є), символ з @icon або "play"
function M.icon(man)
  local i = man and man.icon or ""
  if i:sub(1, 1) == "/" then return fs.exists(i) and i or "play" end
  return i ~= "" and i or "play"
end

-- Рядки «про застосунок»: {icon, text, value}
function M.about(man)
  local r = {}
  if man.name ~= "" then r[#r + 1] = {M.icon(man), man.name} end
  if man.author ~= "" then r[#r + 1] = {"edit", tr("Author"), man.author} end
  if man.version ~= "" then r[#r + 1] = {"file", tr("Version"), man.version} end
  if man.desc ~= "" then r[#r + 1] = {"list", man.desc} end
  if #man.requires > 0 then
    local miss = {}
    for _i, q in ipairs(man.requires) do
      if not sys.has(q) then miss[#miss + 1] = q end
    end
    r[#r + 1] = {#miss == 0 and "ok" or "warning", tr("Needs"), table.concat(man.requires, " ")}
    if #miss > 0 then r[#r + 1] = {"warning", tr("Missing"), table.concat(miss, ", ")} end
  end
  return r
end

function M.edit(script)
  local man = sys.manifest(script)
  if not man then
    ui.notify(tr("Can't open"))
    return false
  end
  local values = read_config(script)
  if not values then return false end
  local fields = man.fields
  local changed = false
  local m = ui.Menu(man.title)

  local function set(i, v)
    local f = fields[i]
    if values[f.key] == v then return end
    local res = write_config(script, f.key, v)
    if not res then
      ui.notify(tr("Can't write"))
      return
    end
    values[f.key] = res
    changed = true
    m:set_value(i, display(f, res))
  end

  local function pick_option(i)
    local f = fields[i]
    local s = ui.Menu(f.label)
    for k, o in ipairs(f.options) do
      local n = s:add(o == values[f.key] and "ok" or "", f.option_labels[k], function()
        set(i, o)
        return true -- закрити
      end)
      if o == values[f.key] then s:select(n) end
    end
    s:show()
  end

  -- Варіанти з файлу: група відкриває підменю, де перший пункт — вона сама
  local function pick_from(i)
    local f = fields[i]
    local tree = choices(f)
    if not tree then
      ui.notify(tr("Can't open"), 2500, "error")
      return
    end
    local cur = values[f.key]
    local s = ui.Menu(f.label)
    local function item(menu, o)
      local n = menu:add(o[1] == cur and "ok" or "", o[2], function()
        set(i, o[1])
        if menu ~= s then s:close() end
        return true -- закрити
      end)
      if o[1] == cur then menu:select(n) end
    end
    for _i, g in ipairs(tree) do
      if not g[3] or #g[3] == 0 then
        item(s, g)
      else
        local mine = g[1] == cur
        for _j, o in ipairs(g[3]) do mine = mine or o[1] == cur end
        local n = s:add(mine and "ok" or "", g[2], function()
          local sub = ui.Menu(g[2])
          item(sub, g)
          sub:separator()
          for _j, o in ipairs(g[3]) do item(sub, o) end
          sub:show()
        end)
        if mine then s:select(n) end
      end
    end
    s:show()
  end

  -- Плата / Модуль групами; зайнятий — лише позначка: це може бути й сам цей застосунок
  local function pick_pin(i)
    local f = fields[i]
    local cur = values[f.key]
    local s = ui.Menu(f.label)
    local function item(v, text, note)
      local n = s:add(v == cur and "ok" or "", text, note, function()
        set(i, v)
        return true -- закрити
      end)
      if v == cur then s:select(n) end
    end
    item("", tr("none"), "")
    local group
    for _i, o in ipairs(pin_items(f)) do
      local p = o[4]
      local g = not p.module and tr("Board") or p.online and tr("Module") or tr("Module") .. ": " .. tr("offline")
      if g ~= group then
        s:separator(g)
        group = g
      end
      item(o[1], o[2], o[3])
    end
    if not group then s:add("warning", tr("Pair a module first")) end
    s:show()
  end

  local function edit(i)
    local f, cur = fields[i], values[fields[i].key]
    if f.type == "bool" then
      set(i, cur == "true" and "false" or "true")
    elseif f.from then
      pick_from(i)
    elseif f.type == "pin" then
      pick_pin(i)
    elseif f.type == "select" then
      pick_option(i)
    elseif f.type == "number" then
      local v = ui.pick_number(f.label, tonumber(cur) or 0,
        {min = f.min, max = f.max, step = f.step, unit = f.unit, help = f.help})
      if v then set(i, string.format("%.10g", v)) end
    elseif f.type == "color" then
      local v = ui.pick_color(f.label, tonumber(cur:sub(2), 16) or 0)
      if v then set(i, string.format("#%06X", v)) end
    else -- text / password
      local v = ui.input(f.label, cur, f.type == "password" and "password" or "plain")
      if v then set(i, v) end
    end
  end

  for i, f in ipairs(fields) do
    m:add(TYPE_ICON[f.type] or "edit", f.label, display(f, values[f.key]), function() edit(i) end)
  end
  if #fields > 0 then
    m:add("refresh", tr("Reset all"), function()
      if ui.ask(tr("Reset to defaults?"), man.title, false) then
        for i, f in ipairs(fields) do set(i, f.default) end
      end
    end)
  else
    m:add("warning", tr("No settings"))
  end
  m.on_menu = function(_m, i)
    local f = fields[i]
    if f and f.help ~= "" then ui.notify(f.help, 5000) end
  end
  m:show()
  return changed
end

-- Те саме текстом (ui.config з термінала): нумерований список «назва [значення]», діалоги ui.* — текстові
function M.edit_text(script)
  local man = sys.manifest(script)
  if not man then
    io.stderr:write(tr("Can't open"), "\n")
    return false
  end
  local values = read_config(script)
  if not values then return false end
  local fields = man.fields
  if #fields == 0 then
    print(man.title .. ": " .. tr("No settings"))
    return false
  end
  local changed = false
  local items = {}
  local function refresh()
    for i, f in ipairs(fields) do items[i] = f.label .. "\t" .. display(f, values[f.key]) end
    items[#fields + 1] = tr("Reset all")
  end
  local function set(f, v)
    if values[f.key] == v then return end
    local res = write_config(script, f.key, v)
    if not res then
      io.stderr:write(tr("Can't write"), "\n")
      return
    end
    values[f.key] = res
    changed = true
  end
  refresh()
  ui.menu(man.title, items, function(i)
    local f = fields[i]
    if not f then
      if ui.ask(tr("Reset to defaults?"), man.title, false) then
        for _i, g in ipairs(fields) do set(g, g.default) end
      end
    else
      if f.help ~= "" then print(f.help) end
      local cur = values[f.key]
      if f.type == "bool" then
        local v = ui.ask(f.label, nil, cur == "true")
        if v ~= nil then set(f, v and "true" or "false") end
      elseif f.from then
        local function pick(title, list) -- -> варіант
          local names = {}
          for k, o in ipairs(list) do names[k] = o[2] end
          local k = ui.menu(title, names)
          return k and list[k]
        end
        local g = pick(f.label, choices(f) or {})
        if g and g[3] and #g[3] > 0 then g = pick(g[2], {{g[1], g[2]}, table.unpack(g[3])}) end
        if g then set(f, g[1]) end
      elseif f.type == "pin" then
        local list = pin_items(f)
        local names = {tr("none")}
        for k, o in ipairs(list) do names[k + 1] = o[2] .. "\t" .. o[3] end
        local k = ui.menu(f.label, names)
        if k then set(f, k == 1 and "" or list[k - 1][1]) end
      elseif f.type == "select" then
        local k = ui.menu(f.label, f.option_labels)
        if k then set(f, f.options[k]) end
      elseif f.type == "number" then
        local v = ui.pick_number(f.label, tonumber(cur) or 0, {min = f.min, max = f.max, unit = f.unit})
        if v then set(f, string.format("%.10g", v)) end
      elseif f.type == "color" then
        local v = ui.pick_color(f.label, tonumber(cur:sub(2), 16) or 0)
        if v then set(f, string.format("#%06X", v)) end
      else
        local v = ui.input(f.label, cur, f.type == "password" and "password" or "plain")
        if v then set(f, v) end
      end
    end
    refresh()
  end)
  return changed
end

-- Папка застосунку-папки ("x/x.lua" -> ".../x"), інакше сам скрипт
local function app_folder(script)
  local dir = script:match("^(.*)/[^/]*$") or ""
  local base = dir:match("([^/]*)$") or ""
  local name = script:match("([^/]*)$")
  return base .. ".lua" == name and dir or nil
end

function M.details(script)
  local man = sys.manifest(script)
  if not man then
    ui.notify(tr("Can't open"))
    return
  end
  local m = ui.Menu(man.title)
  if man.desc ~= "" then
    m:add("file", tr("Description"), function() ui.view_text(man.title, man.desc) end)
  end
  for _i, r in ipairs(M.about(man)) do
    if r[2] ~= man.desc and r[2] ~= man.name then m:add(r[1], r[2], r[3]) end -- назва — у заголовку, опис — окремо
  end
  local folder = app_folder(script)
  local paths = {folder or script}
  local data = fs.app_dir(script)
  if data ~= "" and fs.exists(data) then paths[#paths + 1] = data end
  for _i, p in ipairs(paths) do
    m:add("directory", p, function() -- файл скрипта — відкрити його папку, а не запустити
      ui.open("folder_ro", p == script and (p:match("^(.*)/[^/]*$") or "/") or p)
    end)
  end
  m:show()
end

-- Як меню застосунку на робочому столі / у Files: дії, риска, «Деталі»
function M.menu(script)
  local man = sys.manifest(script)
  if not man then
    ui.notify(tr("Can't open"))
    return
  end
  local m = ui.Menu(man.title)
  if #man.fields > 0 then
    m:add("settings", tr("Settings"), function() M.edit(script) end)
    m:separator()
  end
  m:add("list", tr("Details"), function() M.details(script) end)
  m:show()
end

local function reset_state(script, title)
  local dir = fs.app_dir(script)
  local st = dir ~= "" and dir .. "/state"
  if not st or not fs.exists(st) then -- пункт є завжди; стану ще немає — нічого скидати
    ui.notify(tr("No saved state"))
    return false
  end
  title = title or sys.manifest(script).title
  if not ui.ask(tr("Reset state?"), title .. "\n" .. tr("Progress and records will be deleted"), false) then
    return false
  end
  os.remove(st)
  ui.notify(tr("State reset"))
  return true
end

local function clear_data(script, title)
  local dir = fs.app_dir(script)
  if dir == "" or not fs.exists(dir) then
    ui.notify(tr("No app data"))
    return false
  end
  title = title or sys.manifest(script).title
  if not ui.ask(tr("Clear app data?"), title .. "\n" .. tr("Settings, state and saved files of the app"), false) then
    return false
  end
  ui.notify(tr(fs.remove_all(dir) and "Data cleared" or "Can't delete"))
  return true
end

function M.reset_state(script, title)
  return with_data(script, function() return reset_state(script, title) end)
end

function M.clear_data(script, title)
  return with_data(script, function() return clear_data(script, title) end)
end

return M
