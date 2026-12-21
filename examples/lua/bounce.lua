-- Демо display + циклу кадрів + state.
-- nilka.init() — один раз; nilka.update(dt) і nilka.draw() — щокадру (nilka.fps, за замовчуванням 30).
-- state зберігається у bounce.state поруч і відновлюється при наступному запуску. Back — вийти.
nilka.need_gui() -- графічний: з оболонки — помилка
nilka.fps = 60
nilka.fullscreen = true
local W, H = display.width, display.height
local balls = {}

function nilka.init()
  state = state or {}
  state.runs = (state.runs or 0) + 1
  state.best = state.best or 0
  for i = 1, 6 do
    balls[i] = {
      x = math.random(30, W - 30), y = math.random(30, H - 30),
      vx = math.random(-120, 120), vy = math.random(-120, 120),
      r = math.random(8, 20),
      c = display.rgb(math.random(80, 255), math.random(80, 255), math.random(80, 255)),
    }
  end
end

local t = 0
function nilka.update(dt)
  t = t + dt
  if t > state.best then state.best = t end
  for _, b in ipairs(balls) do
    b.x, b.y = b.x + b.vx * dt, b.y + b.vy * dt
    if display.round then
      -- відбиваємось від кола екрана
      local cx, cy, R = W / 2, H / 2, W / 2 - b.r - 4
      local dx, dy = b.x - cx, b.y - cy
      local d = math.sqrt(dx * dx + dy * dy)
      if d > R then
        local nx, ny = dx / d, dy / d
        local dot = b.vx * nx + b.vy * ny
        b.vx, b.vy = b.vx - 2 * dot * nx, b.vy - 2 * dot * ny
        b.x, b.y = cx + nx * R, cy + ny * R
      end
    else
      if b.x < b.r or b.x > W - b.r then b.vx = -b.vx end
      if b.y < b.r or b.y > H - b.r then b.vy = -b.vy end
    end
  end
end

function nilka.draw()
  display.clear(0x101820)
  for _, b in ipairs(balls) do
    display.fill_circle(math.floor(b.x), math.floor(b.y), b.r, b.c)
  end
  display.text(string.format("%.1f s", t), W // 2, H // 2 - 14, 0xFFFFFF, 28, "center")
  display.text(string.format("run #%d  best %.1f s", state.runs, state.best), W // 2, H // 2 + 20, 0x8090A0, 14, "center")
end
