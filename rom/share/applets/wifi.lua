-- @name Wi-Fi
-- @icon wifi
-- @desc Signal strength (bars run while connecting)
-- @type    applet
local ind = require "indicators"
local phase = 0

local function level(rssi)
  return rssi >= -55 and 4 or rssi >= -67 and 3 or rssi >= -78 and 2 or 1
end

function nilka.draw()
  display.clear()
  local st = wifi.state()
  if st == "off" then return end
  local lit = 0
  if st == "connected" then
    lit = level(wifi.rssi())
  elseif st == "connecting" then
    phase = phase % 4 + 1
    lit = phase
  end
  ind.bars(0, 3, lit, 0xFFFFFF)
end
