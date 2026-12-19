-- @name    About
-- @desc    Program and board information
-- @author  nilka
-- @icon    list
-- Системний застосунок (Параметри -> Пристрій -> Про пристрій). Приклад ui.Menu: сторінки відкриваються з пунктів.

nilka.need_gui() -- графічний: з оболонки — помилка

local i = sys.info()

local function mb(bytes)
  return string.format("%d MB", bytes // (1024 * 1024))
end

local function program()
  local m = ui.Menu(_("Program"))
  m:add("home", i.os, i.version) -- назва й версія — одним рядком (влазить на круглому)
  m:add("image", "LVGL", i.lvgl)
  local cc, ver = i.compiler:match("^(%S+)%s+(.+)$") -- "GCC 15.2" -> назва ліворуч, версія праворуч
  m:add("settings", cc or i.compiler, ver)
  m:show()
end

local function board()
  local m = ui.Menu(_("Board"))
  m:add("home", i.board)
  m:add("charge", i.chip)
  if i.mhz > 0 then
    m:add("settings", "CPU", string.format("%d \u{D7} %d %s", i.cores, i.mhz, _("MHz"))) -- 2 × 240 MHz
  else
    m:add("settings", "CPU", _("%d cores", i.cores))
  end
  if i.flash > 0 then m:add("drive", "Flash", mb(i.flash)) end
  if i.psram > 0 then m:add("drive", "PSRAM", mb(i.psram)) end
  if i.heap_total > 0 then m:add("list", "RAM", string.format("%d KB", i.heap_total // 1024)) end
  m:add("image", string.format("%dx%d%s", i.width, i.height, i.round and _(" round") or ""))
  -- Ввід — кожен окремим пунктом (разом «сенсор + енкодер» на круглому не влазить)
  if sys.has("touch") then m:add("keyboard", _("touch")) end
  if sys.has("encoder") then m:add("refresh", _("encoder")) end
  if sys.has("keys") then m:add("keyboard", _("keys")) end
  if i.mac ~= "" then m:add("wifi", i.mac) end
  m:show()
end

local m = ui.Menu(_("About"))
m:add("home", _("Program"), program)
m:add("settings", _("Board"), board)
m:show()
