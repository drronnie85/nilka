-- @type desklet
require "setting"
return {
  icon = "refresh", name = _("Rotation"),
  value = function() return (ui.rotation() * 90) .. "\u{B0}" end,
  open = function() ui.set_rotation((ui.rotation() + 1) % 4) end, -- тап — наступні 90° (застосується в LVGL-таску)
}
