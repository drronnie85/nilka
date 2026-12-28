-- @type desklet
require "setting"
-- Скидання — модальна консоль (ui.console): видно, що стирається, закрити не можна; скрипт сам перезавантажить
local function reset_menu()
  local m = ui.Menu(_("Factory reset"))
  for _i, keep in ipairs({true, false}) do
    m:add(keep and "wifi" or "trash", keep and _("Keep WiFi") or _("Reset all"), function()
      if ui.ask(_("Reset settings and reboot?"), _("Apps, users and all files in /home will be removed"), false) then
        ui.console("reset -y -v --reboot" .. (keep and " --keep-wifi" or ""))
      end
    end)
  end
  m:show()
end

return {icon = "trash", name = _("Factory reset"), admin = true, open = reset_menu}
