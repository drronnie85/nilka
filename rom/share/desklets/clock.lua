-- @name Clock
-- @icon bell
-- @desc Time and date
-- @config seconds bool "Seconds" default=false
-- @type    desklet
local DAYS = {_("Monday"), _("Tuesday"), _("Wednesday"), _("Thursday"), _("Friday"), _("Saturday"), _("Sunday")}

function nilka.init()
  nilka.fps = config.seconds and 1 or 0.5
end

function nilka.draw()
  display.clear()
  local c, w, h = ui.colors(), display.width, display.height
  local t = time.now()
  if not t then
    display.text("--:--", w // 2, h // 2 - 36, c.text_dim, 48, "center")
    return
  end
  local s = string.format("%02d:%02d", t.hour, t.min)
  if config.seconds then s = s .. string.format(":%02d", t.sec) end
  display.text(s, w // 2, h // 2 - 40, c.text, 48, "center")
  display.text(string.format("%s, %d.%02d", DAYS[t.wday], t.day, t.month), w // 2, h // 2 + 14, c.text_dim, 20, "center")
end
