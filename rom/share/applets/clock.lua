-- @name Clock
-- @icon bell
-- @desc Time (after it is synchronized)
-- @config seconds bool "Seconds" default=false
-- @type    applet
function nilka.init()
  nilka.fps = config.seconds and 1 or 0.5
end

function nilka.draw()
  display.clear()
  local t = time.now()
  if not t then return end
  local s = config.seconds and string.format("%02d:%02d:%02d", t.hour, t.min, t.sec) or string.format("%02d:%02d", t.hour, t.min)
  display.text(s, 0, 0, 0xFFFFFF, 14)
end
