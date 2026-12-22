-- @type desklet
require "setting"
-- WiFi: стан у значенні (назва мережі — лише на прямокутному, на круглому не влазить)
local function value()
  if not wifi.enabled() then return _("off") end
  if info.round then return _("on") end
  return wifi.state() == "connected" and wifi.ssid() or _("on")
end
return {icon = "wifi", name = "WiFi", value = value, open = app("wifi")}
