-- @type desklet
require "setting"
-- Вільно у /flash; тап — властивості тому
return {
  icon = "drive", name = "Flash", admin = true, interval = 10000,
  value = function()
    local inf = fs.info("/flash")
    return inf and size_text(inf.free) or "\u{2014}"
  end,
  open = function() ui.open("volume", "/flash") end,
}
