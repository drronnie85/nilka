-- @type desklet
require "setting"
-- Вільно на картці; тап — властивості тому (форматування — там)
return {
  icon = "sd", name = "SD", admin = true, interval = 10000,
  value = function()
    local inf = fs.info("/sd")
    return inf and size_text(inf.free) or "\u{2014}"
  end,
  open = function() ui.open("volume", "/sd") end,
}
