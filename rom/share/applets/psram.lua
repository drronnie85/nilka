-- @name PSRAM
-- @icon drive
-- @desc Free external memory (PSRAM)
-- @config style select "Style" default=value options=value,icon
-- @type    applet
local ind = require "indicators"
local GOOD, WARN, BAD = 0x40D060, 0xFFC040, 0xFF5050

local function size(kb)
  if kb >= 10 * 1024 then return string.format("%dM", kb // 1024) end
  if kb >= 1024 then return string.format("%d.%dM", kb // 1024, kb % 1024 * 10 // 1024) end
  return string.format("%dK", kb)
end

function nilka.draw()
  display.clear()
  local m = sys.heap().psram
  if not m or (m.total or 0) == 0 then return end
  local kb = m.free // 1024
  local c = kb > 1024 and GOOD or kb > 256 and WARN or BAD
  if config.style == "icon" then
    ind.gauge(0, 4, 18, 9, (m.total - m.free) * 100 // m.total, c)
  else
    display.text(size(kb), 0, 0, c, 14)
  end
end
