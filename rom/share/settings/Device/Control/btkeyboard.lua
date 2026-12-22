-- @type desklet
require "setting"
-- Зовнішня BLE-клавіатура: стан; тап — пошук, сполучення, забути
local STATE = {connecting = "Connecting", connected = "Connected"}
return {
  icon = "keyboard", name = _("Keyboard"), open = app("bluetooth", "keyboard"),
  visible = function()
    return btkeyboard.available and btkeyboard.enabled() and btkeyboard.status().state ~= "restart"
  end,
  value = function()
    local st = btkeyboard.status()
    if st.addr ~= "" then return _(STATE[st.state] or "Asleep") end
  end,
}
