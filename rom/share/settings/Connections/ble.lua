-- @type desklet
require "setting"
-- Перемикач BLE. Один стек NimBLE на все: зовнішня клавіатура, спостерігач і передавач (ble.*), nilka як клавіатура.
-- Діє після перезапуску (стек бере пам'ять на старті): доти біля стану — ↻
local function pending() return btkeyboard.status().state == "restart" end

return {
  icon = "bluetooth", name = "BLE", admin = true,
  visible = function() return btkeyboard.available end,
  value = function() return onoff(btkeyboard.enabled()) .. (pending() and " \u{F021}" or "") end,
  open = function()
    btkeyboard.set_enabled(not btkeyboard.enabled())
    if pending() and ui.ask(_("Restart now?"), _("BLE is switched on and off by a restart."), true) then sys.reboot() end
  end,
}
