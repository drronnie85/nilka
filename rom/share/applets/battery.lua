-- @name Battery
-- @icon battery
-- @desc Charge level; from USB — lightning
-- @config style select "Style" default=icon options=icon,value
-- @type    applet
local ind = require "indicators"
nilka.fps = 0.5

function nilka.draw()
  display.clear()
  if not battery.available then return end
  local level, usb = battery.level(), battery.usb()
  local pc = usb and battery.computer() -- комп'ютер (COM-порт) або режим USB-накопичувача, а не зарядка
  if level < 0 and not usb then return end
  local l = level < 0 and 100 or level
  local c = l > 40 and 0x40D060 or l > 15 and 0xFFC040 or 0xFF5050
  if config.style == "value" then
    display.text((pc and display.symbol("usb") .. " " or usb and display.symbol("charge") or "") .. (level < 0 and "" or battery.mv() > 4400 and "" or level .. "%"), 0, 0, c, 14)
  elseif pc then
    display.text(display.symbol("usb"), 0, 0, c, 14)
  else
    ind.battery(0, 3, l, c, usb)
  end
end
