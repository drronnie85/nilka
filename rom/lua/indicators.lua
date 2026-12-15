-- Малі індикатори для віджетів статусбару (і будь-якого полотна display.*): смужка-рівень, батарейка, палички сигналу.
-- local ind = require "indicators"; ind.gauge(x, y, w, h, percent, color); ind.battery(x, y, percent, color, charging);
-- ind.bars(x, y, lit, color [, off_color]). Повертають ширину намальованого.
local M = {}

M.OFF = 0x46505A -- погаслий колір (палички, рамка)

-- Рамка 1 px, зазор 1 px, заливка за часткою
function M.gauge(x, y, w, h, percent, color)
  display.rect(x, y, w, h, color, 2)
  local inner = w - 4
  local fw = math.max(1, inner * math.max(0, math.min(100, percent)) // 100)
  display.fill_rect(x + 2, y + 2, fw, h - 4, color, 1)
  return w
end

-- Батарейка 20 x 11 з «носиком»; charging — блискавка поверх
function M.battery(x, y, percent, color, charging)
  M.gauge(x, y, 20, 11, percent, color)
  display.fill_rect(x + 20, y + 3, 2, 5, color)
  if charging then
    local s = display.symbol("charge")
    local tw = display.text_size(s, 14)
    display.text(s, x + 10 - tw // 2, y - 4, 0x101418, 14)
  end
  return 22
end

-- 4 палички зростаючої висоти (12 px), lit — скільки світиться
function M.bars(x, y, lit, color, off)
  for i = 0, 3 do
    local h = 3 + i * 3
    display.fill_rect(x + i * 4, y + 12 - h, 2, h, i < lit and color or (off or M.OFF), 1)
  end
  return 14
end

return M
