-- @name    Extension
-- @desc    Extension module: pins, pairing, state
-- @author  nilka
-- @icon    shuffle
-- Системний застосунок (Параметри -> Зв'язок -> Розширення). Піни плати (Лілка) або модуль по ESP-NOW (ext.*);
-- керування — root (ui.require_admin). Екран перебудовується, коли змінились ввімкнення / стан / модуль.

nilka.need_gui() -- графічний: з оболонки — помилка

local shown = ""

local function admin(fn, ...)
  ui.require_admin(fn, ...)
end

local function signature(s)
  return tostring(s.enabled) .. s.state .. s.mac
end

-- Перелік пінів: що вміє, чим зайнятий
local function show_pins(title, module)
  local s = ui.Menu(title)
  for _i, p in ipairs(ext.pins()) do
    if p.module == module then
      s:add(p.used and "ok" or nil, p.label, p.used or (p.adc and "ADC " or "") .. (p.strapping and "BOOT" or ""))
    end
  end
  s:show()
end

local function count(module)
  local n = 0
  for _i, p in ipairs(ext.pins()) do
    if p.module == module then n = n + 1 end
  end
  return n
end

local function build(m)
  local s = ext.status()
  shown = signature(s)
  local sel = m:selected()
  m:clear()
  if s.has_local then
    m:add("list", _("Board"), count(false) .. " " .. _("pins"), function() show_pins(_("Board"), false) end)
    m:separator()
  end
  if s.state == "pairing" then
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
      if i then
        m:add("list", i.chip, count(true) .. " " .. _("pins"), function() show_pins(_("Module"), true) end)
        m:add("drive", _("Version"), i.firmware)
      end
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
