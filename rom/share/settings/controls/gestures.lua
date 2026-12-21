return {
  icon = "loop", name = _("Knob gestures"),
  visible = function() return sys.has("encoder") end,
  value = function() return onoff(ui.spin_gestures()) end,
  open = function(m, i)
    ui.set_spin_gestures(not ui.spin_gestures())
    m:set_value(i, onoff(ui.spin_gestures()))
  end,
}
