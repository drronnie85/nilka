-- @name    App info
-- @desc    Settings, details, state and data of a Lua app
-- @author  nilka
-- @icon    settings
-- Системний застосунок: екрани модуля appconfig для C++-частини ОС (Files, робочий стіл).
-- Аргументи: settings|details|reset|clear SCRIPT [TITLE]
nilka.need_gui()

local cfg = require("appconfig")
local what, script, title = ...
if not script then
  ui.notify(_("No app"))
  return
end
if what == "settings" then
  cfg.edit(script)
elseif what == "details" then
  cfg.details(script)
elseif what == "reset" then
  cfg.reset_state(script, title)
elseif what == "clear" then
  cfg.clear_data(script, title)
end
