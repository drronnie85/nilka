-- @name    Hello
-- @desc    Example package app
-- @author  nilka
-- @version 1.0
-- @icon    home

local who = arg[1] or _("world")
local t0 = sys.millis()

function nilka.draw()
    local w, h = display.width, display.height
    display.clear(display.rgb(20, 30, 60))
    display.text(_("Hello, %s!", who), w / 2, h / 2 - 20, 0xFFFFFF, 28, "center")
    display.text(_("Installed from a package"), w / 2, h / 2 + 20, 0x9AA4AE, 14, "center")
    display.text(string.format("%.0f s", (sys.millis() - t0) / 1000), w / 2, h / 2 + 44, 0x707880, 14, "center")
end
