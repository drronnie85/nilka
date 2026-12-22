-- @type desklet
require "setting"
-- Домашня папка (/home): на /sd чи /flash; вміст не переноситься
return {
  icon = "home", name = _("Home"), admin = true,
  value = function() return fs.home() end,
  open = function()
    local p = ui.pick_folder(_("Home folder"), fs.home())
    if p and not fs.set_home(p) then ui.notify(_("Only on /sd or /flash")) end
  end,
}
