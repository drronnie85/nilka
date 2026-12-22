-- @type desklet
require "setting"
local function language_menu()
  local m = ui.Menu(_("Language"))
  local cur, at = ui.language(), nil
  for _i, l in ipairs(ui.languages()) do
    local i = m:add(l.code == cur and "ok" or nil, l.name, function(m, i)
      if l.code ~= cur then
        if at then m:set(at, {icon = ""}) end
        m:set(i, {icon = "ok"}) -- видно одразу: екрани перебудуються, скрипт — заново (повернеться сюди)
        ui.set_language(l.code)
      end
      return true
    end)
    if l.code == cur then
      at = i
      m:select(i)
    end
  end
  m:show()
end

return {
  icon = "list", name = _("Language"), open = language_menu,
  value = function()
    for _i, l in ipairs(ui.languages()) do
      if l.code == ui.language() then return l.short end
    end
  end,
}
