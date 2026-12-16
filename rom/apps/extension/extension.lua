-- @name    Extension
-- @desc    Extension module: pins, pairing, state
-- @author  nilka
-- @icon    shuffle
-- Системний застосунок (Settings -> Devices -> Extension). Піни плати (Лілка) або модуль по ESP-NOW (ext.*);
-- керування — root (ui.require_admin). Екран перебудовується, коли змінились джерело / ввімкнення / стан / модуль.

nilka.need_gui() -- графічний: з оболонки — помилка

local shown = ""

local function admin(fn, ...)
  ui.require_admin(fn, ...)
end

local function signature(s)
  return s.source .. tostring(s.enabled) .. s.state .. s.mac
end

local function pinNames(i)
  local names = {}
  for _i, p in ipairs(i.pins) do names[#names + 1] = p.name end
  return table.concat(names, " ")
end

local function build(m)
  local s = ext.status()
  shown = signature(s)
  local sel = m:selected()
  m:clear()
  local loc = s.source == "local"
  if s.has_local then
    m:add("shuffle", _("Pins"), loc and _("Board") or _("Module"), function()
      admin(ext.set_source, loc and "module" or "local")
    end)
  end
  if loc then
    local i = ext.info()
    if i then m:add("list", pinNames(i)) end
  elseif s.state == "pairing" then
    m:add("refresh", _("Hold BOOT"))
    m:add("close", _("Cancel"), function() admin(ext.pair_stop) end)
  else
    if s.paired then
      m:add("power", _("Module"), s.enabled and _("on") or _("off"), function()
        admin(ext.set_enabled, not s.enabled)
      end)
      local state = s.state == "connected" and "Connected" or s.state == "searching" and "Searching..." or "Off"
      m:add(s.state == "connected" and "ok" or "wifi", _("State"), _(state))
      local i = s.state == "connected" and ext.info()
      if i then m:add("list", i.chip, #i.pins .. " " .. _("pins")) end
      m:add(nil, s.mac)
    end
    m:add("plus", s.paired and _("Pair new") or _("Pair"), function() admin(ext.pair) end)
    if s.paired then
      m:add("trash", _("Forget"), function()
        if ui.ask(_("Forget module?"), s.mac, false) then admin(ext.forget) end
      end)
    end
  end
  if sel and sel <= m:count() then m:select(sel) end
end

local m = ui.Menu(_("Extension"))
build(m)
m.interval = 300
m.on_tick = function(m)
  if signature(ext.status()) ~= shown then build(m) end
end
m:show()
