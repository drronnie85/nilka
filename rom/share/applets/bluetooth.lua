-- @name Bluetooth
-- @icon bluetooth
-- @desc Bluetooth audio: blue — connected, grey — connecting
-- @type    applet
function nilka.draw()
  display.clear()
  if not btaudio or not btaudio.available then return end
  local st = btaudio.status().state
  if st == "idle" then return end
  display.text(display.symbol("bluetooth"), 0, 0, st == "connecting" and 0x46505A or 0x3C8CFF, 14)
end
