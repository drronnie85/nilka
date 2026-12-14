-- @name    Status bar
-- @desc    What the status bar shows
-- @author  nilka
-- @icon    list
-- Системний застосунок (Settings -> Display -> Status bar). Тап — наступний режим віджета по колу
-- (off -> value -> icon або off -> on); віджети, яких на платі немає, statusbar.widgets() не дає.

nilka.need_gui() -- графічний: з оболонки — помилка

local ICONS = {mem = "sd", psram = "drive", fps = "refresh", clock = "bell", ext = "usb", net = "wifi",
               bt = "bluetooth", bat = "battery"}

local m = ui.Menu(_("Status bar"))
local ws = statusbar.widgets()

local function refresh(m)
  ws = statusbar.widgets()
  for i, w in ipairs(ws) do m:set_value(i, _(w.mode)) end
end

for _i, w in ipairs(ws) do
  m:add(ICONS[w.key], _(w.name), _(w.mode), function(m, i)
    local cur = ws[i]
    local k = 1
    for j, md in ipairs(cur.modes) do
      if md == cur.mode then k = j end
    end
    statusbar.set_mode(cur.key, cur.modes[k % #cur.modes + 1])
    refresh(m)
  end)
end
m:show()
