-- @type desklet
require "setting"
return {
  icon = "bell", name = _("System sounds"), open = app("sound", "sounds"),
  visible = function() return sounds.available end,
}
