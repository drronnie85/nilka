-- @type desklet
require "setting"
return {
  icon = "volume", name = _("Sound"), open = app("sound"),
  visible = function() return audio.available or buzzer.available or mic.available end,
  value = function() return audio.available and (feedback.volume() .. "%") or nil end,
}
