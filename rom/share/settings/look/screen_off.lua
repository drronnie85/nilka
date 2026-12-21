local function off_text(v) return v == 0 and _("never") or _("%d min", v) end

return {
  icon = "power", name = _("Screen off"),
  value = function() return off_text(screensaver.get().off) end,
  open = function(m, i)
    local s = ui.Menu(_("Screen off"))
    local cur = screensaver.get().off
    for _i, v in ipairs({0, 1, 2, 5, 10, 15, 30, 60}) do
      local k = s:add(v == cur and "ok" or nil, off_text(v), function()
        screensaver.set{off = v}
        m:set_value(i, off_text(v))
        return true
      end)
      if v == cur then s:select(k) end
    end
    s:show()
  end,
}
