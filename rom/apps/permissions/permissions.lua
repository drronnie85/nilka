-- @name    Permissions
-- @desc    What Lua apps may use: network, files, microphone...
-- @author  nilka
-- @icon    ok
-- Без аргументу — усі застосунки; аргумент — шлях скрипта (довгий тап на ярлику -> «Дозволи»).
nilka.need_gui()

local KIND = {}
for _i, k in ipairs(perm.kinds()) do KIND[k.name] = k end
KIND["*"] = {title = _("Everything, even private files"), icon = "warning"}
local ANSWER = {allow = _("allowed"), deny = _("denied"), ask = _("ask")}
local ORDER = {"allow", "deny", "ask"}
local INDEX = {allow = 1, deny = 2, ask = 3}

local function kind(name)
  return KIND[name] or KIND[name:match("^[^.]+")] or {title = name, icon = "file"}
end

-- Дозволи застосунків із сервісами спільні для пристрою: без sudo — пароль адміністратора
local function change(fn, ...)
  local ok, err = fn(...)
  if ok or err ~= "permission denied" then return ok, err end
  local granted, ok2, err2 = ui.require_admin(fn, ...)
  return granted and ok2, granted and err2 or err
end

local function choose(a, p)
  local items = {}
  for i, v in ipairs({_("Allow"), _("Deny"), _("Ask")}) do
    items[i] = v .. (i == INDEX[p.answer] and "\t\u{F00C}" or "")
  end
  local i = ui.menu(kind(p.name).title, items)
  local new = i and ORDER[i]
  if not new or new == p.answer then return end
  local was = p.answer
  local ok, err = change(perm.set, a.id, p.name, new)
  if not ok then return ui.notify(err or "?", 3000, "error") end
  p.answer = new
  local now = perm.get(a.id)
  if was == "allow" and now and now.running and ui.ask(a.title, _("The app is running. Close it?"), false) then
    perm.stop(a.id)
  end
end

local function app_menu(a)
  local m = ui.Menu(a.title)
  if #a.items == 0 then m:add("ok", _("Asks for nothing")) end
  for _i, p in ipairs(a.items) do
    local k = kind(p.name)
    m:add(k.icon, k.title, ANSWER[p.answer], function(m, i)
      choose(a, p)
      m:set_value(i, ANSWER[p.answer])
    end)
    if p.reason ~= "" then m:separator(p.reason) end
  end
  if #a.items > 0 then
    m:separator()
    m:add("refresh", _("Forget answers"), function()
      local ok, err = change(perm.forget, a.id)
      if not ok then ui.notify(err or "?", 3000, "error") return end
      return true
    end)
  end
  m:show()
end

if arg[1] then
  local a = perm.get(arg[1])
  if a then app_menu(a) else ui.notify(_("No permissions needed")) end
  return
end

local m = ui.Menu(_("Permissions"))
m.on_show = function(m)
  local at = m:selected()
  m:clear()
  local list = perm.list()
  if #list == 0 then m:add("ok", _("No apps with permissions")) end
  for _i, a in ipairs(list) do
    local yes, n = 0, #a.items
    for _j, p in ipairs(a.items) do if p.answer == "allow" then yes = yes + 1 end end
    m:add("list", a.title, yes .. " / " .. n, function() app_menu(perm.get(a.id) or a) end)
  end
  if at and at > 0 then m:select(at) end
end
m:show()
