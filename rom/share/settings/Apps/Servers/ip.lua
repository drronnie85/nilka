-- @type desklet
require "setting"
-- Адреса пристрою — спільна для всіх серверів
local function online() return wifi.state() == "connected" and wifi.ip() ~= "" end
return {
  icon = "wifi",
  name = function() return online() and "IP" or _("Waiting for WiFi") end,
  value = function() return online() and wifi.ip() or nil end,
  interval = 1000,
}
