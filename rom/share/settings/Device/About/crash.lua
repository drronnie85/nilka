-- @type desklet
require "setting"
local CRASH_LOG = "/var/log/crash.log"
return {
  icon = "warning", name = _("Crash report"),
  visible = function() return fs.exists(CRASH_LOG) end,
  open = function() ui.open("text", CRASH_LOG) end,
}
