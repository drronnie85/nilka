-- @type desklet
require "setting"
-- Розкладки екранної клавіатури (system/keyboard.h): тап — увімкнути / вимкнути. Нові — пакети (keyboards/)
local function keyboard_menu()
  local m = ui.Menu(_("Keyboard"))
  local more = false
  local function build(m)
    local sel = m:selected()
    m:clear()
    for _i, k in ipairs(keyboard.layouts()) do
      m:add("keyboard", k.name, _(k.enabled and "on" or "off"), function(m)
        if keyboard.set_enabled(k.id, not k.enabled) then
          build(m)
        else
          ui.notify(_("At least one layout is needed"))
        end
      end)
    end
    if more then
      m:separator()
      m:add("download", _("More layouts"), function()
        ui.launch("/rom/apps/packages/packages.lua", "keyboards")
      end)
    end
    if sel and sel <= m:count() then m:select(sel) end
  end
  m.interval = 100
  local function check(m) -- після показу: pkg читає списки репозиторіїв
    m.on_tick = nil
    if more ~= repo_has("keyboard") then
      more = not more
      build(m)
    end
  end
  m.on_show = function(m)
    build(m)
    m.on_tick = check
  end
  build(m)
  m:show()
end

return {icon = "keyboard", name = _("Keyboard"), open = keyboard_menu}
