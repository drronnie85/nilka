-- @type desklet
require "setting"
-- Резервна копія (команда backup)
return {
  icon = "save", name = _("Create"), admin = true,
  open = function()
    ui.notify(_("Creating backup..."), 60000)
    ui.notify(os.execute("backup -q") and _("Backup created") or _("Backup failed"))
  end,
}
