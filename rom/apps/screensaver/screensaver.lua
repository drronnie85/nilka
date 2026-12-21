-- @name    Screensaver
-- @desc    Picture or animated script on the whole screen when nobody touches the device
-- @author  nilka
-- @icon    eye_close
-- Системний застосунок (Параметри -> Екран і звук -> Заставка): файл (нема / .lua / картинка / GIF) і час бездіяльності.

nilka.need_gui() -- графічний: з оболонки — помилка

local function basename(p)
  return p:match("([^/]+)$") or p
end

local exts = {"lua"}
for _i, e in ipairs(wallpaper.image_exts) do exts[#exts + 1] = e end

local unsaved -- хвилини зберігаються раз на секунду / при виході, не на кожен клац
local function flush()
  if unsaved then screensaver.set{minutes = unsaved} end
  unsaved = nil
end

local m = ui.Menu(_("Screensaver"))
local i_file

local function refresh()
  local f = screensaver.get().file
  m:set_value(i_file, f == "" and _("none") or basename(f))
end

i_file = m:add("image", _("File"), "", function()
  local cur = screensaver.get().file
  local s = ui.Menu(_("Screensaver"))
  s:add(cur == "" and "ok" or nil, _("None"), function()
    screensaver.set{file = ""}
    s:close()
  end)
  s:add(cur ~= "" and "ok" or nil, _("Choose file"), function()
    local p = ui.pick_file(_("Screensaver"), cur ~= "" and cur or nil, exts)
    if p then
      screensaver.set{file = p}
      s:close()
    end
  end)
  if cur ~= "" then s:select(2) end
  s:show()
  refresh()
end)
m:slider("refresh", _("After"), {min = 1, max = 60, step = 1, value = screensaver.get().minutes, unit = " " .. _("min")},
  function(_m, _i, v) unsaved = v end)
m:add("play", _("Preview"), function()
  if not screensaver.show() then ui.notify(_("No screensaver"), 2000, "silent") end
end)
m.interval = 1000
m.on_tick = flush
refresh()
m:show()
flush()
