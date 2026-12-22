-- @type desklet
require "setting"
-- Хвилини зберігаються раз на секунду / при виході, не на кожен клац
local unsaved
local function flush()
  if unsaved then screensaver.set{minutes = unsaved} end
  unsaved = nil
end

return {
  icon = "refresh", name = _("After"), interval = 1000, tick = flush, done = flush,
  slider = function()
    return {min = 1, max = 60, step = 1, value = unsaved or screensaver.get().minutes, unit = " " .. _("min")}
  end,
  change = function(v) unsaved = v end,
}
