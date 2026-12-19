-- @name    Widgets
-- @desc    Widgets on the desktop
-- @author  nilka
-- @icon    list
-- Які віджети на робочому столі: тап — увімкнути / вимкнути. На столі віджет — ярлик на його файл (desktop.add), тому
-- переносять, налаштовують і прибирають його там само, як ярлики (довгий тап). Довгий тап тут — налаштування й деталі.

nilka.need_gui()

local cfg = require "appconfig"
local m = ui.Menu(_("Widgets"))
local list = desktop.widgets()

local function on(w) return desktop.has(w.path) and _("on") or _("off") end

for _i, w in ipairs(list) do
  m:add(cfg.icon(w), w.name, on(w), function(m, i)
    if desktop.has(w.path) then
      desktop.remove(w.path)
    else
      local ok, err = desktop.add(w.path)
      if not ok then ui.notify(err, 2500, "error") end
    end
    m:set_value(i, on(w))
  end)
end
m.on_menu = function(_m, i)
  if list[i] then cfg.menu(list[i].path) end
end
m:show()
