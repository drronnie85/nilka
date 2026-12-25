-- @type desklet
require "setting"
local function is_admin(name)
  return name == "root" or users.can_sudo(name)
end

-- Новий пароль: root міняє будь-кому; сам собі — зі старим
local function change_password(name)
  local old
  if not users.is_root() then
    old = ui.input(_("Old password"), "", true)
    if not old then return end
  end
  local p = ui.input(name .. ": " .. _("Password"), "", true)
  if not p or p == "" then return end
  local ok, err = users.set_password(name, p, old)
  ui.notify(ok and _("Password changed") or err)
end

local function user_page(name)
  local m = ui.Menu(name)
  local function build(m)
    m:clear()
    local u = users.find(name)
    if not u then return m:close() end
    m:add("list", _("Groups"), table.concat(users.groups_of(name), ", "))
    m:add("home", _("Folder"), u.home)
    m:add("eye_close", _("Password"), function() change_password(name) end)
    m:add(ui.user_icon(name), _("Icon"), function() ui.open("icon", name) end)
    m:add("power", _("Active"), users.enabled(name) and _("on") or _("off"), function(m)
      local ok, err = users.set_enabled(name, not users.enabled(name))
      if not ok then ui.notify(err) end
      build(m)
    end)
    if name ~= "root" then
      local sudo = users.can_sudo(name)
      m:add("settings", "sudo", sudo and _("on") or _("off"), function(m)
        local ok, err = (sudo and users.remove_from_group or users.add_to_group)(name, "sudo")
        if not ok then ui.notify(err) end
        build(m)
      end)
      m:add("trash", _("Delete"), function()
        if not ui.ask(_("Remove user?"), name, false) then return end
        local ok, err = users.remove(name)
        if not ok then ui.notify(err) end
        return ok
      end)
    end
  end
  build(m)
  m.on_show = build -- іконку могли змінити
  m:show()
end

local function auto_login_menu()
  local m = ui.Menu(_("Auto login"))
  local cur = users.auto_login()
  m:add(cur == "" and "ok" or "eye_close", _("Off"), function()
    users.set_auto_login("")
    return true
  end)
  for _i, u in ipairs(users.list()) do
    if users.enabled(u.name) then
      local i = m:add(u.name == cur and "ok" or ui.user_icon(u.name), u.name, function()
        users.set_auto_login(u.name)
        return true
      end)
      if u.name == cur then m:select(i) end
    end
  end
  m:show()
end

local function users_menu()
  local m = ui.Menu(_("Users"))
  local function build(m)
    local sel = m:selected()
    m:clear()
    local me = users.session() or users.current()
    m:add("shuffle", _("Switch user"), function() ui.open("switch_user") end) -- поверх; передумав — назад
    m:add("power", _("Log out"), me, function() ui.open("logout") end)
    if not is_admin(me) then
      m:add("eye_close", _("Password"), function() change_password(me) end)
      m:add(ui.user_icon(me), _("Icon"), function() ui.open("icon", me) end)
    end
    local auto = users.auto_login()
    m:add("loop", _("Auto login"), auto == "" and _("off") or auto, admin(auto_login_menu))
    for _i, u in ipairs(users.list()) do
      if not u.system then m:add(ui.user_icon(u.name), u.name, admin(function() user_page(u.name) end)) end
    end
    m:add("plus", _("Add user"), admin(function()
      local n = ui.input(_("User name"), "", "plain")
      if not n or n == "" then return end
      local ok, err = users.add(n)
      if not ok then return ui.notify(err) end
      change_password(n) -- без пароля вхід заблоковано
    end))
    if sel and sel <= m:count() then m:select(sel) end
  end
  build(m)
  m.on_show = build
  m:show()
end

return {icon = function() return ui.user_icon(users.session() or users.current()) end, name = _("Users"), open = users_menu}
