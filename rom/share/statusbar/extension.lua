-- @name Extension
-- @icon shuffle
-- @desc Extension module: green — connected, grey — searching, blue — pairing
function nilka.draw()
  display.clear()
  if not ext or not ext.status then return end
  local s = ext.status()
  if s.source ~= "module" or s.state == "off" then return end
  local c = s.state == "connected" and 0x40D060 or s.state == "pairing" and 0x3C8CFF or 0x46505A
  display.text(display.symbol("shuffle"), 0, 0, c, 14)
end
