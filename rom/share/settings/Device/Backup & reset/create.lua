-- @type desklet
require "setting"
-- Резервна копія (команда backup) — у консолі на екрані
return {
  icon = "save", name = _("Create"), admin = true,
  open = function() ui.console("backup -v") end,
}
