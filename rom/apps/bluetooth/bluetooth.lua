-- @name    Bluetooth
-- @desc    Bluetooth speaker: search, connect, forget
-- @author  nilka
-- @icon    bluetooth
-- Системний застосунок (Settings -> Devices -> Bluetooth). Колонка — через міст на співпроцесорі (btaudio.*);
-- керування — root (ui.require_admin). Екран перебудовується, коли змінився btaudio.status().revision.

nilka.need_gui() -- графічний: з оболонки — помилка

local shown = -1

local function admin(fn, ...)
  ui.require_admin(fn, ...)
end

local function build(m)
  local st = btaudio.status()
  shown = st.revision
  local sel = m:selected()
  m:clear()
  if not btaudio.available() then
    m:add("warning", _("No BT bridge"))
    return
  end
  -- Стан поточної колонки і явна дія: відключитись (звук — у навушники) / підключитись знову
  if st.peer == "" then
    m:add("bluetooth", _("No speaker"))
  else
    m:add(st.state == "streaming" and "volume" or "bluetooth", st.peer_name, _(st.state_name))
  end
  if st.state ~= "idle" then
    m:add("close", _("Disconnect"), function() admin(btaudio.disconnect) end)
  elseif st.peer ~= "" then
    m:add("play", _("Connect"), function() admin(btaudio.connect_last) end)
  end
  m:add("refresh", st.scanning and _("Scanning...") or _("Scan"), function() btaudio.scan() end)
  for _i, d in ipairs(btaudio.devices()) do
    m:add(d.addr == st.peer and "ok" or "audio", d.name ~= "" and d.name or d.addr, function()
      admin(btaudio.connect, d.addr, d.name)
    end)
  end
  if st.peer ~= "" then
    m:add("trash", _("Forget"), function()
      if ui.ask(_("Forget speaker?"), st.peer_name, false) then admin(btaudio.forget) end
    end)
  end
  if sel and sel <= m:count() then m:select(sel) end
end

local m = ui.Menu("Bluetooth")
build(m)
m.interval = 300
m.on_tick = function(m)
  if btaudio.status().revision ~= shown then build(m) end
end
local st = btaudio.status()
if btaudio.available() and st.state == "idle" and not st.scanning then
  btaudio.scan() -- одразу шукаємо: найчастіше сюди заходять підключити нову колонку
end
m:show()
