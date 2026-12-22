-- @type desklet
require "setting"
return {
  icon = "play", name = _("Preview"),
  open = function()
    if not screensaver.show() then ui.notify(_("No screensaver"), 2000, "silent") end
  end,
}
