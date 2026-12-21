-- Буфер рендеру: рядків у двох буферах внутрішньої RAM (ui.set_buffer_lines; діє з перезапуску)
local function lines_text()
  local now, saved = ui.buffer_lines()
  if now == saved then return _("%d lines", now) end
  return _("%d lines", now) .. " \u{2192} " .. saved -- обрано інше: буде після перезапуску
end

local function buffer_menu(parent, at)
  local m = ui.Menu(_("Screen buffer"))
  local _now, saved = ui.buffer_lines()
  local hint = {[20] = _("more RAM"), [30] = _("balanced"), [40] = _("smoothest")}
  for _i, n in ipairs({20, 30, 40}) do
    local i = m:add(n == saved and "ok" or nil, _("%d lines", n), hint[n], admin(function()
      if n ~= select(2, ui.buffer_lines()) then
        ui.set_buffer_lines(n)
        parent:set_value(at, lines_text())
        if ui.ask(_("Restart now?"), _("The screen buffer changes after a restart."), true) then sys.reboot() end
      end
      m:close()
    end))
    if n == saved then m:select(i) end
  end
  m:show()
end

return {icon = "eye", name = _("Screen buffer"), value = lines_text, open = buffer_menu}
