-- @type desklet
require "setting"
-- Журнал (dmesg): знімок у /tmp і перегляд
return {
  icon = "list", name = _("Log"),
  open = function()
    local p = "/tmp/dmesg.txt"
    local f = io.open(p, "wb")
    if not f then return ui.notify(_("Can't open")) end
    f:write(sys.syslog())
    f:close()
    ui.open("text", p)
  end,
}
