-- @name    Status bar
-- @desc    What the status bar shows and where
-- @author  nilka
-- @icon    list
-- Системний застосунок (Параметри -> Екран і звук -> Статусбар). Підписи груп «Ліворуч / По центру / Праворуч / Вимкнено», під
-- кожним — віджети в порядку показу. Тап — меню віджета: Налаштування (@config; діють одразу), Деталі. Довгий тап — перенести:
-- енкодер / ↑↓ пересувають віджет, крізь підпис — в іншу групу («Вимкнено» — не показувати); тап / A — готово.
-- Розстановка — налаштування статусбару (statusbar.layout), не віджета; застосовується одразу, ще під час перенесення.

nilka.need_gui() -- графічний: з оболонки — помилка

local cfg = require "appconfig"

local GROUPS = {{"left", _("Left")}, {"center", _("Center")}, {"right", _("Right")}, {"off", _("Off")}}

local m = ui.Menu(_("Status bar"))
local rows = {} -- паралельно пунктам меню: {group = "left"} — підпис, {w = віджет} — віджет

local function fill()
  m:clear()
  rows = {}
  local ws, byId, used = statusbar.widgets(), {}, {}
  for _i, w in ipairs(ws) do byId[w.id] = w end
  local lay = statusbar.layout()
  lay.off = {}
  for _g, g in ipairs(GROUPS) do
    if g[1] == "off" then -- що не в жодній групі (і нове з пакетів)
      for _i, w in ipairs(ws) do
        if not used[w.id] then lay.off[#lay.off + 1] = w.id end
      end
    end
    m:separator(g[2])
    rows[#rows + 1] = {group = g[1]}
    for _i, id in ipairs(lay[g[1]] or {}) do
      local w = byId[id]
      if w and not used[id] then
        used[id] = true
        m:add(cfg.icon(w), w.name, function() cfg.menu(w.path) end)
        rows[#rows + 1] = {w = w}
      end
    end
  end
end

-- Розстановка зі списку: група — за найближчим підписом вище
local function save()
  local lay, group = {left = {}, center = {}, right = {}, off = {}}, "left"
  for _i, r in ipairs(rows) do
    if r.group then
      group = r.group
    else
      table.insert(lay[group], r.w.id)
    end
  end
  lay.off = nil
  statusbar.set_layout(lay)
end

m.on_menu = function(m, i)
  if rows[i] and rows[i].w then m:move(i) end
end

m.on_move = function(_m, a, b)
  rows[a], rows[b] = rows[b], rows[a]
  save() -- наживо: віджет одразу переїжджає на статусбарі
end

m.on_move_end = save

fill()
m:show()
