-- @name Extension
-- @icon shuffle
-- @desc Extension module: green — connected (blinks on traffic), grey — searching, blue — pairing
-- @type    applet
local seen, dim, shown = nil, false, nil
nilka.fps = 3

function nilka.draw()
  local s = ext and ext.status and ext.status()
  -- Обмін є — кадр через кадр тьмяніший; тиша — рівний колір. Не змінилось — не перемальовувати
  dim = s and s.state == "connected" and seen ~= nil and s.activity ~= seen and not dim or false
  seen = s and s.activity
  local look = (s and s.state or "off") .. tostring(dim)
  if look == shown then return end
  shown = look
  display.clear()
  if not s or s.state == "off" then return end
  local c = dim and 0x1C6030 or s.state == "connected" and 0x40D060 or s.state == "pairing" and 0x3C8CFF or 0x46505A
  display.text(display.symbol("shuffle"), 0, 0, c, 14)
end
