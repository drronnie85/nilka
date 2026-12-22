-- @type desklet
require "setting"
local function language_menu()
  local m = ui.Menu(_("Language"))
  local at
  for _i, l in ipairs(ui.languages()) do
    local i = m:add(l.code == ui.language() and "ok" or nil, l.name, function(m, i)
      if l.code == ui.language() then return true end
      ui.set_language(l.code) -- усі екрани — новою мовою на місці; меню лишається
      if at then m:set(at, {icon = ""}) end
      m:set(i, {icon = "ok"})
      m:set_title(_("Language"))
      at = i
    end)
    if l.code == ui.language() then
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
