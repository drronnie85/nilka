// ui.* без екрана. Скрипт без права на екран (Context::screen: запущено не з екрана, сервіс без screen=yes, `lua`
// без --screen) не відкриває на пристрої нічого: діалоги йдуть текстом у його термінал (telnet, консоль) — їх бачить
// лише той, хто запустив, тож видати їх за системне вікно не вийде; без термінала (cron, сервіс, фонова задача) —
// nil і запис у журнал. ui.Menu і полотно — помилка (ядро перевіряє й саме: needScreen у modules.cpp/display.cpp).
// Сервіс зі screen=yes показує на екрані, але з "[ім'я] " у заголовку.
#include "runtime.h"

#include <lua.hpp>
#include <nilka.h>

namespace luart {
namespace {

const char TUI[] = R"lua(
local screen, has_term, svc, read_path = ...
local DIALOGS = {"alert", "ask", "input", "menu", "pick_number", "pick_file", "pick_folder", "pick_color", "view_text"}
local C = {}
for _i, k in ipairs(DIALOGS) do C[k] = ui[k] end
C.notify, C.require_admin, C.Menu = ui.notify, ui.require_admin, ui.Menu

if screen then
  -- Сервіс на екрані: видно, хто питає
  local tag = "[" .. svc .. "] "
  for _i, k in ipairs(DIALOGS) do
    local f = C[k]
    if f then ui[k] = function(title, ...) return f(tag .. tostring(title), ...) end end
  end
  if C.notify then ui.notify = function(t, ...) return C.notify(tag .. tostring(t), ...) end end
  if C.Menu then ui.Menu = function(t, ...) return C.Menu(tag .. tostring(t), ...) end end
  return
end

ui.Menu = function()
  error("ui.Menu: graphical app — start it from the screen", 2)
end

if not has_term then
  for _i, k in ipairs(DIALOGS) do
    local name = "ui." .. k
    ui[k] = function(title)
      sys.log(name .. " (" .. tostring(title) .. "): no screen and no terminal")
      return nil
    end
  end
  ui.notify = function(t) sys.log("notify: " .. tostring(t)) end
  ui.require_admin = function(fn, ...)
    if users.is_root() then return true, fn(...) end
    return false
  end
  ui.config = function()
    sys.log("ui.config: no screen and no terminal")
    return false
  end
  return
end

-- Текстом у термінал
local function w(...) io.write(...) end
local function line(prompt) return term.readline(prompt) end
local function trim(s) return (s:gsub("^%s+", ""):gsub("%s+$", "")) end

ui.alert = function(title, text)
  w(tostring(title), "\n")
  if text and text ~= "" then w(tostring(text), "\n") end
  line("[Enter] ")
end

local YES = {y = true, yes = true, ["т"] = true, ["Т"] = true, ["так"] = true, ["Так"] = true, ["ТАК"] = true}
local NO = {n = true, no = true, ["н"] = true, ["Н"] = true, ["ні"] = true, ["Ні"] = true, ["НІ"] = true}
ui.ask = function(title, text, default_yes)
  local def = default_yes == nil and true or default_yes and true or false
  local q = tostring(title)
  if text and text ~= "" then q = q .. ": " .. tostring(text) end
  q = q .. (def and " [Y/n] " or " [y/N] ")
  while true do
    local a = line(q)
    if a == nil then return nil end
    a = trim(a)
    if a == "" then return def end
    if YES[a] or YES[a:lower()] then return true end
    if NO[a] or NO[a:lower()] then return false end
  end
end

ui.input = function(title, default, masked)
  default = default and tostring(default) or ""
  if masked then
    local s = term.getpass(tostring(title) .. (default ~= "" and " [Enter — keep]" or "") .. ": ")
    if s == nil then return nil end
    if s == "" and default ~= "" then return default end
    return s
  end
  local s = line(tostring(title) .. (default ~= "" and (" [" .. default .. "]") or "") .. ": ")
  if s == nil then return nil end
  if s == "" then return default end
  return s
end

local function show_items(title, items)
  w(tostring(title), "\n")
  for i, it in ipairs(items) do
    local s = tostring(it)
    local a, b = s:match("^(.-)\t(.*)$")
    if a then s = a .. "  [" .. b .. "]" end
    w(string.format("%3d) %s\n", i, s))
  end
end

-- ui.menu(title, items [, fn]): номер пункту; Enter — назад. З fn — меню лишається, поки fn не поверне true
ui.menu = function(title, items, fn)
  while true do
    show_items(title, items)
    local i
    while true do
      local s = line("#: ")
      if s == nil or trim(s) == "" then return nil end
      i = math.tointeger(tonumber(trim(s)))
      if i and items[i] ~= nil then break end
      w("1..", #items, "\n")
    end
    if not fn then return i end
    if fn(i) then return nil end
  end
end

local function num(v)
  if v == math.floor(v) then return math.tointeger(v) or v end
  return v
end

ui.pick_number = function(title, value, o)
  o = o or {}
  if o.help and o.help ~= "" then w(o.help, "\n") end
  local range = ""
  if o.min or o.max then
    range = " [" .. (o.min and tostring(num(o.min)) or "") .. ".." .. (o.max and tostring(num(o.max)) or "") .. "]"
  end
  local unit = (o.unit and o.unit ~= "") and (" " .. o.unit) or ""
  while true do
    local s = line(string.format("%s%s (%s%s): ", tostring(title), range, tostring(num(value)), unit))
    if s == nil then return nil end
    s = trim(s)
    if s == "" then return num(value) end
    local v = tonumber(s)
    if v and (not o.min or v >= o.min) and (not o.max or v <= o.max) then return num(v) end
    w("?\n")
  end
end

local function pick(title, dir, exts, folder)
  local list = {}
  if type(exts) == "string" then
    for e in exts:gmatch("[^,%s]+") do list[#list + 1] = (e:gsub("^%.", "")):lower() end
  elseif type(exts) == "table" then
    for _i, e in ipairs(exts) do list[#list + 1] = (tostring(e):gsub("^%.", "")):lower() end
  end
  local hint = #list > 0 and (" (*." .. table.concat(list, ", *.") .. ")") or ""
  while true do
    local p = read_path(tostring(title) .. hint .. (dir and (" [" .. dir .. "]") or "") .. ": ", dir)
    if p == nil then return nil end
    if folder then
      if fs.is_dir(p) then return p end
      w(p, ": not a folder\n")
    elseif fs.exists(p) and not fs.is_dir(p) then
      local ext = (p:match("%.([^./]+)$") or ""):lower()
      local ok = #list == 0
      for _i, e in ipairs(list) do ok = ok or e == ext end
      if ok then return p end
      w(p, ": wrong type\n")
    else
      w(p, ": not found\n")
    end
  end
end
ui.pick_file = function(title, dir, exts) return pick(title, dir, exts, false) end
ui.pick_folder = function(title, dir) return pick(title, dir, nil, true) end

ui.pick_color = function(title, rgb)
  rgb = rgb or 0x808080
  while true do
    local s = line(string.format("%s #RRGGBB (#%06X): ", tostring(title), rgb))
    if s == nil then return nil end
    s = trim(s)
    if s == "" then return rgb end
    local h = s:match("^#?(%x%x%x%x%x%x)$")
    if h then return tonumber(h, 16) end
    w("?\n")
  end
end

ui.view_text = function(title, text)
  w(tostring(title), "\n", tostring(text or ""), "\n")
end

ui.notify = function(t) io.stderr:write(tostring(t), "\n") end

-- Від root без екрана: є sudo
ui.require_admin = function(fn, ...)
  if users.is_root() then return true, fn(...) end
  io.stderr:write("requires root: run with sudo\n")
  return false
end

ui.config = function(script)
  local changed = require("appconfig").edit_text(script)
  ui._reload_config(script)
  return changed
end
)lua";

} // namespace

void openTextUi(lua_State* L) {
    const Context* ctx = context(L);
    if (ctx && ctx->screen && ctx->service.empty())
        return; // звичайна програма на екрані: діалоги — як є
    if (NILKA_LITE && ctx && ctx->widget)
        return; // рядки стола читають лише стан (ui.brightness): текстові діалоги — зайві 10-20 КБ
    if (loadBuiltin(L, TUI, sizeof(TUI) - 1, "=tui") != LUA_OK) {
        nilka::os::log("[lua] tui: %s\n", lua_tostring(L, -1));
        lua_pop(L, 1);
        return;
    }
    lua_pushboolean(L, ctx && ctx->screen);
    lua_pushboolean(L, ctx && bool(ctx->readByte));
    lua_pushstring(L, ctx ? ctx->service.c_str() : "");
    lua_pushcfunction(L, readPath);
    if (lua_pcall(L, 4, 0, 0) != LUA_OK) { // ui.* лишаються екранні — без права на екран needScreen дасть помилку
        nilka::os::log("[lua] tui: %s\n", lua_tostring(L, -1));
        lua_pop(L, 1);
    }
}

} // namespace luart
