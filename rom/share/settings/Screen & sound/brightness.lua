-- @type desklet
require "setting"
-- Яскравість змінюється наживо, а зберігається раз на секунду / при виході (не на кожен клац)
local unsaved
return {
  icon = "eye", name = _("Brightness"),
  visible = function() return ui.brightness() ~= nil end,
  slider = function() return {min = 5, max = 100, step = 5, value = ui.brightness(), unit = "%"} end,
  change = function(v)
    ui.set_brightness(v, false)
    unsaved = v
  end,
  interval = 1000,
  tick = function() if unsaved then ui.set_brightness(unsaved) unsaved = nil end end,
  done = function() if unsaved then ui.set_brightness(unsaved) unsaved = nil end end,
}
