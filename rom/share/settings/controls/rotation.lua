return {
  icon = "refresh", name = _("Rotation"),
  value = function() return (ui.rotation() * 90) .. "\u{B0}" end,
  open = function(m, i) -- тап — наступні 90°
    local r = (ui.rotation() + 1) % 4
    ui.set_rotation(r) -- застосується в LVGL-таску
    m:set_value(i, (r * 90) .. "\u{B0}")
  end,
}
