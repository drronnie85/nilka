-- @type desklet
require "setting"
-- Зберігає feedback (із затримкою); на кожну зміну — короткий тон
return {
  icon = "volume", name = _("Volume"),
  visible = function() return audio.available end,
  slider = function() return {min = 0, max = 100, step = 5, value = feedback.volume(), unit = "%"} end,
  change = function(v)
    feedback.set_volume(v)
    audio.tone(880, 60, "sine", 60)
  end,
}
