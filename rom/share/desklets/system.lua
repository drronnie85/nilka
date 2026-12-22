-- @name System
-- @icon list
-- @desc Memory and storage
-- @type    desklet
nilka.fps = 0.5

local function size(b)
  if b >= 1e9 then return string.format("%.1f GB", b / 1e9) end
  if b >= 1e6 then return string.format("%.1f MB", b / 1e6) end
  return string.format("%d KB", math.floor(b / 1024))
end

local disk, diskAt = nil, -1e9 -- вільне місце рахується довго

function nilka.draw()
  display.clear()
  local c, w, h = ui.colors(), display.width, display.height
  if sys.millis() - diskAt > 60000 then
    disk = fs.info("/sd") or fs.info("/flash")
    diskAt = sys.millis()
  end
  local heap = sys.heap()
  local rows = {{"RAM", heap.ram}, {"PSRAM", heap.psram}, {_("Disk"), disk}}
  local step = h // 3
  for i, r in ipairs(rows) do
    local v, y = r[2], (i - 1) * step
    if v and (v.total or 0) > 0 then
      local free = v.free or (v.total - v.used)
      display.text(r[1], 0, y, c.text, 14)
      display.text(size(free), w, y, c.text_dim, 14, "right")
      display.fill_rect(0, y + 19, w, 6, c.surface2, 3)
      local n = math.floor(w * (1 - free / v.total))
      if n > 5 then display.fill_rect(0, y + 19, n, 6, c.primary, 3) end
    end
  end
end

function nilka.tap()
  ui.launch("/rom/apps/about/about.lua")
end
