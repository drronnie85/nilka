-- @name    Wallpaper
-- @desc    Color, picture or animated script under all screens
-- @author  nilka
-- @icon    image
-- Системний застосунок (Параметри -> Екран і звук -> Шпалери). Пункти залежать від типу: нема -> колір -> картинка -> скрипт.

nilka.need_gui() -- графічний: з оболонки — помилка

local function index(list, v)
  for i, x in ipairs(list) do
    if x == v then return i end
  end
  return 1
end

local function nextOf(list, v)
  return list[index(list, v) % #list + 1]
end

local function basename(p)
  return p:match("([^/]+)$") or p
end

-- Контраст із темою: світла тема — темний текст, темна — світлий. Шпалери, що не пасують, — лише після «так»
local function theme_light()
  for _i, t in ipairs(ui.themes()) do
    if t.id == ui.theme() then return t.light end
  end
  return false
end

local function color_luma(c)
  return ((c >> 16 & 0xFF) * 77 + (c >> 8 & 0xFF) * 150 + (c & 0xFF) * 29) >> 8
end

-- luma — 0..255 або nil (не вдалося прочитати: не питаємо)
local function contrast_ok(luma)
  if not luma then return true end
  local light = theme_light()
  if light and luma < 100 then
    return ui.ask(_("Are you sure?"), _("These wallpapers are dark: the light theme's dark text may be hard to read"), false)
  elseif not light and luma > 160 then
    return ui.ask(_("Are you sure?"), _("These wallpapers are light: the dark theme's light text may be hard to read"), false)
  end
  return true
end

local function image_ok(path)
  return path == "" or contrast_ok(wallpaper._luma(path))
end

local build

build = function(m, sel)
  m:clear()
  local w = wallpaper.get()
  m:add("image", _("Type"), _(w.mode), function(m, i)
    -- наступний тип; той, що не пасує до теми і від якого відмовились, — пропустити
    local mode = nextOf(wallpaper.modes, w.mode)
    while (mode == "image" and not image_ok(w.image)) or (mode == "color" and not contrast_ok(color_luma(w.color))) do
      mode = nextOf(wallpaper.modes, mode)
    end
    wallpaper.set{mode = mode}
    build(m, i)
  end)
  -- Колір: тло в режимі «колір», а для картинки — поля навколо (по центру / вписати)
  if w.mode == "color" or w.mode == "image" then
    m:add("tint", w.mode == "color" and _("Color") or _("Fill"), string.format("#%06X", w.color), function(m, i)
      local c = ui.pick_color(_("Color"), w.color)
      if c and (w.mode ~= "color" or contrast_ok(color_luma(c))) then
        wallpaper.set{color = c}
        build(m, i)
      end
    end)
  end
  if w.mode == "image" then
    m:add("shuffle", _("Placement"), _(w.fit), function(m, i)
      wallpaper.set{fit = nextOf(wallpaper.fits, w.fit)}
      w = wallpaper.get()
      m:set_value(i, _(w.fit))
    end)
  end
  if w.mode == "image" or w.mode == "script" then
    local img = w.mode == "image"
    local cur = img and w.image or w.script
    m:add("file", _("File"), cur ~= "" and basename(cur) or _("choose"), function(m, i)
      local p = ui.pick_file(img and _("Image") or _("Script"), cur ~= "" and cur or nil,
                             img and wallpaper.image_exts or {"lua"})
      if p and (not img or image_ok(p)) then
        wallpaper.set(img and {image = p} or {script = p})
        build(m, i)
      end
    end)
  end
  if sel and sel <= m:count() then m:select(sel) end
end

local m = ui.Menu(_("Wallpaper"))
build(m)
m:show()
