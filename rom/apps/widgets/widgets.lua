-- @name    Widgets
-- @desc    Widgets on the desktop
-- @author  nilka
-- @icon    list
-- Віджети робочого столу: «На робочому столі» (у порядку показу) і «Вимкнено». Тап — меню віджета (Налаштування, Деталі),
-- довгий тап / Start — перенести (і між групами), як у статусбарі.

nilka.need_gui()

local cfg = require "appconfig"
local m = ui.Menu(_("Widgets"))
local rows = {} -- паралельно пунктам: {group = "on"|"off"} або {w = віджет}

local function add(w)
  m:add(cfg.icon(w), w.name, function() cfg.menu(w.path) end)
  rows[#rows + 1] = {w = w}
end

local function fill()
  local ws, byId, used = desktop.widgets(), {}, {}
  for _i, w in ipairs(ws) do byId[w.id] = w end
  m:separator(_("On desktop"))
  rows[1] = {group = "on"}
  for _i, id in ipairs(desktop.layout()) do
    if byId[id] then
      used[id] = true
      add(byId[id])
    end
  end
  m:separator(_("Off"))
  rows[#rows + 1] = {group = "off"}
  for _i, w in ipairs(ws) do
    if not used[w.id] then add(w) end
  end
end

local function save()
  local ids = {}
  for i = 1, #rows do
    if rows[i].group == "off" then break end
    if rows[i].w then ids[#ids + 1] = rows[i].w.id end
  end
  desktop.set_layout(ids)
end

m.on_menu = function(m, i)
  if rows[i] and rows[i].w then m:move(i) end
end
m.on_move = function(_m, a, b)
  rows[a], rows[b] = rows[b], rows[a]
end
m.on_move_end = save

fill()
m:show()
