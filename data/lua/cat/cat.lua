-- Кіт-барабанщик: б'є лапами під твої натискання.
--   Лілка: ← — ліва лапа, → — права, A — обидві (поки тримаєш). B — вийти.
--   Knob:  енкодер вліво/вправо — ліва/права лапа, тап — обидві. Свайп згори — вийти.
nilka.fullscreen = true

local W, H = display.width, display.height

local no = image.load("no.bmp")
local left = image.load("left.bmp")
local right = image.load("right.bmp")
local both = image.load("both.bmp")

-- Картинка по центру (на круглому 360x360 — посередині кола)
local x = (W - no.width) // 2
local y = (H - no.height) // 2

local HOLD = 0.15 -- скільки показувати лапу після клацу енкодера / тапу (с)
local leftT, rightT, bothT = 0, 0, 0
local pose = nil

local function hit()
  if buzzer.available then buzzer.play(40, 100) end
end

function nilka.update(dt)
  local s = controller.get_state()
  leftT, rightT, bothT = leftT - dt, rightT - dt, bothT - dt

  -- Енкодер (Knob): кожен клац — удар відповідною лапою
  if s.rotate < 0 then leftT = HOLD; hit() end
  if s.rotate > 0 then rightT = HOLD; hit() end
  if s.gesture == "tap" then bothT = HOLD; hit() end

  -- Кнопки (Лілка): удар при натисканні, лапа внизу, поки тримаєш (і щонайменше HOLD — швидкий клац теж видно)
  if s.left.just_pressed then leftT = HOLD; hit() end
  if s.right.just_pressed then rightT = HOLD; hit() end
  if s.a.just_pressed then bothT = HOLD; hit() end

  local l = s.left.pressed or leftT > 0
  local r = s.right.pressed or rightT > 0
  if s.a.pressed or bothT > 0 or (l and r) then
    pose = both
  elseif l then
    pose = left
  elseif r then
    pose = right
  else
    pose = no
  end
end

function nilka.draw()
  display.clear(0)
  display.image(pose or no, x, y)
end
