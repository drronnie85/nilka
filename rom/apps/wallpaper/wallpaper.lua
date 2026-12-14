-- @name    Wallpaper
-- @desc    Color, picture or animated script under all screens
-- @author  nilka
-- @icon    image
-- Системний застосунок (Settings -> Display -> Wallpaper). Пункти залежать від типу: нема -> колір -> картинка -> скрипт.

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

local build

build = function(m, sel)
  m:clear()
  local w = wallpaper.get()
  m:add("image", _("Type"), _(w.mode), function(m, i)
    wallpaper.set{mode = nextOf(wallpaper.modes, w.mode)}
    build(m, i)
  end)
  -- Колір: тло в режимі «колір», а для картинки — поля навколо (по центру / вписати)
  if w.mode == "color" or w.mode == "image" then
    m:add("tint", w.mode == "color" and _("Color") or _("Fill"), string.format("#%06X", w.color), function(m, i)
      local c = ui.pick_color(_("Color"), w.color)
      if c then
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
      if p then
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
