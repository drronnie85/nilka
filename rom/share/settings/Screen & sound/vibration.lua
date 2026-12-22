-- @type desklet
require "setting"
return {
  icon = "bell", name = _("Vibration"),
  visible = function() return vibro.available end,
  value = function() return onoff(feedback.vibro()) end,
  open = function()
    feedback.set_vibro(not feedback.vibro())
    if feedback.vibro() then vibro.play("click") end -- увімкнули — один раз; вимкнули — тиша
  end,
}
