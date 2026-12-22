-- @type desklet
require "setting"
return {
  icon = "/rom/apps/sound/mic.png", name = _("Microphone"), open = app("sound", "microphone"),
  visible = function() return mic.available end,
  value = function() return onoff(mic.enabled()) end,
}
