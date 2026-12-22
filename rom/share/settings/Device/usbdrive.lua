-- @type desklet
require "setting"
return {
  icon = "usb", name = _("USB drive"), admin = true,
  visible = function() return ui.can_open("usbdrive") end,
  open = function() ui.open("usbdrive") end,
}
