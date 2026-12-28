-- @type desklet
require "setting"
return {
  icon = "refresh", name = _("Wake on motion"),
  visible = function() return imu.available end,
  value = function() return onoff(screensaver.get().motion) end,
  open = function() screensaver.set{motion = not screensaver.get().motion} end,
}
