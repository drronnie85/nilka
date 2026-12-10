-- Демо controller: стан вводу раз на кадр.
-- Енкодер / стрілки (s.next/s.prev) — рухають кульку по колу, тап / A — змінює колір, тач — точка під пальцем.
-- Внизу — останній жест і натиснуті кнопки. Back — вийти.
local W, H = display.width, display.height
local cx, cy = W // 2, H // 2
local R = math.min(W, H) // 2 - 40

local angle = 0
local colors = {0xFF5050, 0x50FF80, 0x5090FF, 0xFFD040, 0xD060FF}
local ci = 1
local last = "-"
local keys = ""
local touch = nil
local caps = controller.caps()

function nilka.update(dt)
  local s = controller.get_state()
  angle = angle + (s.next - s.prev) * 10   -- енкодер на Knob, стрілки на Лілці
  if s.activate then ci = ci % #colors + 1 end
  if s.gesture then last = s.gesture .. (s.swipe and (" (" .. s.swipe .. ")") or "") end
  if s.rotate ~= 0 then last = "rotate " .. s.rotate end

  local k = {}
  for _, name in ipairs({"up", "down", "left", "right", "a", "b", "c", "d", "select", "start"}) do
    if s[name].pressed then k[#k + 1] = name end
  end
  keys = table.concat(k, " ")
  touch = s.touch.pressed and s.touch or nil
end

function nilka.draw()
  display.clear(0x101820)
  display.circle(cx, cy, R, 0x304050)
  local a = math.rad(angle - 90)
  display.fill_circle(cx + math.floor(R * math.cos(a)), cy + math.floor(R * math.sin(a)), 14, colors[ci])
  if touch then
    display.fill_circle(touch.x, touch.y, 10, 0xFFFFFF)
  end
  display.text(last, cx, cy - 20, 0xFFFFFF, 20, "center")
  display.text(keys, cx, cy + 10, 0xA0C0FF, 14, "center")
  local c = {}
  for _, n in ipairs({"keys", "encoder", "touch"}) do
    if caps[n] then c[#c + 1] = n end
  end
  display.text(table.concat(c, "+"), cx, cy + 40, 0x607080, 14, "center")
end
