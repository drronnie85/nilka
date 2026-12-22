-- @type desklet
require "setting"
return {
  icon = "home", name = "mDNS", interval = 1000,
  visible = function() return wifi.state() == "connected" and wifi.ip() ~= "" end,
  value = function() return wifi.hostname() .. ".local" end,
}
