-- @name    About
-- @desc    Program and board information
-- @author  nilka
-- @icon    list
-- Сторінки теки Параметрів «Про пристрій» — аргументом: "program", "board"; без нього — меню з обох. Приклад ui.Menu: сторінки відкриваються з пунктів.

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
  m:add("image", i.round and _("Round") or _("Rectangular"), string.format("%d\u{D7}%d", i.width, i.height))
  -- Ввід — кожен окремим пунктом (разом «сенсор + енкодер» на круглому не влазить)
  if sys.has("touch") then m:add("keyboard", _("touch")) end
  if sys.has("encoder") then m:add("refresh", _("encoder")) end
  if sys.has("keys") then m:add("keyboard", _("keys")) end
  if i.mac ~= "" then m:add("wifi", i.mac) end
  m:show()
end

if arg[1] == "program" then return program() end
if arg[1] == "board" then return board() end

local m = ui.Menu(_("About"))
m:add("home", _("Program"), program)
m:add("settings", _("Board"), board)
m:show()
