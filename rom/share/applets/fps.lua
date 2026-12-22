-- @name FPS
-- @icon video
-- @desc Frames per second on the screen
-- @type    applet
local at, lv, pushed = sys.millis(), ui.frames()

function nilka.draw()
  local now = sys.millis()
  local l, p = ui.frames()
  local dt = now - at
  local n = math.max(l - lv, p - pushed) -- LVGL або прямі кадри (Lua) — що більше
  at, lv, pushed = now, l, p
  display.clear()
  if dt > 0 then display.text(string.format("%df", (n * 1000 + dt // 2) // dt), 0, 0, 0x60E060, 14) end
end
