-- @type desklet
require "setting"
-- Скидання — модальна консоль (sys.factory_reset): видно, що стирається, закрити не можна; скрипт сам перезавантажить
local function reset_menu()
  local m = ui.Menu(_("Factory reset"))
  for _i, keep in ipairs({true, false}) do
    m:add(keep and "wifi" or "trash", keep and _("Keep WiFi") or _("Reset all"), function()
      if ui.ask(_("Reset settings and reboot?"), _("Apps, users and all files in /home will be removed"), false) then
        if not sys.factory_reset(keep) then ui.notify(_("Busy")) end
      end
    end)
  end
  m:show()
end

return {icon = "trash", name = _("Factory reset"), admin = true, open = reset_menu}
