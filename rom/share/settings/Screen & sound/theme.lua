-- @type desklet
require "setting"
-- Тема: кольори інтерфейсу + її шпалери (system/theme.h). Вбудовані — Темна / Світла, решта — пакети (themes/).
-- Вибір перебудовує екрани; теки стола й цей вибір відкриваються знову (ui.set_theme)
local function theme_name()
  for _i, t in ipairs(ui.themes()) do
    if t.id == ui.theme() then return t.name end
  end
  return ui.theme()
end

local function theme_menu()
  local m = ui.Menu(_("Theme"))
  local more = false
  local function build(m)
    m:clear()
    local cur, at = ui.theme(), nil
    for _i, t in ipairs(ui.themes()) do
      local i = m:add(t.preview ~= "" and t.preview or "tint", t.name, t.id == cur and "\u{F00C}" or nil, function(m, i)
        if t.id ~= ui.theme() then
          if at then m:set_value(at, nil) end
          m:set_value(i, "\u{F00C}") -- видно одразу: екрани перебудуються, скрипт — заново (повернеться сюди)
          ui.set_theme(t.id)
        end
        return true
      end)
      if t.id == cur then at = i end
    end
    if more then
      m:separator()
      m:add("download", _("More themes"), function()
        ui.launch("/rom/apps/packages/packages.lua", "themes")
      end)
    end
    return at
  end
  -- «Ще теми» — лише коли в репозиторіях є невстановлені (або списків ще немає: невідомо). Перевірка — після показу
  local function check(m)
    m.on_tick = nil
    if more ~= repo_has("theme") then
      more = not more
      local sel = m:selected()
      build(m)
      if sel and sel <= m:count() then m:select(sel) end
    end
  end
  local at = build(m)
  if at then m:select(at) end
  m.interval = 100
  m.on_tick = check
  m.on_show = function(m) -- з «Ще теми» могли поставити нову
    build(m)
    m.on_tick = check
  end
  m:show()
end

return {icon = "tint", name = _("Theme"), value = theme_name, open = theme_menu}
