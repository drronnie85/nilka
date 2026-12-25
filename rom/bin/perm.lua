-- @name    perm
-- @desc    Show and change permissions of Lua apps
-- @author  nilka
-- @version 1.0

-- perm                     — застосунки й відповіді
-- perm APP                 — докладно: що просить і навіщо
-- perm allow|deny|ask APP PERMISSION...   ("*" — повна довіра, і до особистих файлів)
-- perm forget APP          — прибрати всі відповіді
-- perm dev [DIR [off]]     — папки для розробки: змінений скрипт звідти не питає знову
-- APP — назва пакета або шлях скрипта; -u USER — чужі (root)
local args, user = {}, nil
do
  local i = 1
  while i <= #arg do
    if arg[i] == "-u" and arg[i + 1] then
      user = arg[i + 1]
      i = i + 1
    else
      args[#args + 1] = arg[i]
    end
    i = i + 1
  end
end

local function die(...)
  io.stderr:write("perm: ", ...)
  io.stderr:write("\n")
  os.exit(1)
end

local USAGE = "usage: perm [-u USER] [APP] | allow|deny|ask APP PERMISSION... | forget APP | dev [DIR [off]]"

local function get(what)
  -- відносний шлях — від поточної папки; без "/" — назва пакета, а немає такого — файл
  local a = perm.get(what:find("/", 1, true) and fs.path(what) or what, user)
  if not a and fs.exists(what) then a = perm.get(fs.path(what), user) end
  return a or die(what, ": no such app")
end

local cmd = args[1]
if cmd == "-h" or cmd == "--help" then
  print(USAGE)
  local names = {}
  for _i, k in ipairs(perm.kinds()) do names[#names + 1] = k.name end
  print("permissions: " .. table.concat(names, " ") .. " *")
elseif not cmd then
  local list = perm.list(user)
  if #list == 0 then print("no apps with permissions") end
  for _i, d in ipairs(perm.trusted(user)) do print(string.format("%-20s development folder", d)) end
  for _i, a in ipairs(list) do
    local t = {}
    for _j, p in ipairs(a.items) do t[#t + 1] = p.name .. "=" .. p.answer end
    print(string.format("%-20s %s", a.name, table.concat(t, " ")))
  end
elseif cmd == "allow" or cmd == "deny" or cmd == "ask" then
  if #args < 3 then die(USAGE) end
  local a = get(args[2])
  for i = 3, #args do
    local ok, err = perm.set(a.id, args[i], cmd, user)
    if not ok then die(err) end
  end
elseif cmd == "dev" then
  if #args == 1 then
    for _i, d in ipairs(perm.trusted(user)) do print(d) end
  elseif #args == 2 or #args == 3 and args[3] == "off" then
    local ok, err = perm.trust(fs.path(args[2]), #args == 2, user)
    if not ok then die(args[2], ": ", err) end
  else
    die(USAGE)
  end
elseif cmd == "forget" then
  if #args ~= 2 then die(USAGE) end
  local ok, err = perm.forget(get(args[2]).id, user)
  if not ok then die(err or "can't write") end
elseif #args == 1 then
  local a = get(cmd)
  print(a.title .. "  (" .. a.id .. ")" .. (a.running and "  running" or ""))
  if #a.items == 0 then print("  no permissions") end
  for _i, p in ipairs(a.items) do
    print(string.format("  %-10s %-6s %s", p.name, p.answer, p.reason ~= "" and p.reason or p.declared and "" or "(not declared)"))
  end
else
  die(USAGE)
end
