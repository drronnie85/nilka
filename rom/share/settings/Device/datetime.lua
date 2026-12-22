-- @type desklet
require "setting"
local function time_known() return os.time() > 1700000000 end
local function time_value(fmt) return time_known() and os.date(fmt) or _("unknown") end
local function zone_name()
  local tz, name = time.zone()
  return name and _(name) or tz
end

local function zone_menu()
  local m = ui.Menu(_("Time zone"))
  local cur = time.zone()
  for _i, z in ipairs(time.zones()) do
    local i = m:add(z.tz == cur and "ok" or nil, _(z.name), function()
      time.set_zone(z.name)
      return true
    end)
    if z.tz == cur then m:select(i) end
  end
  m:show()
end

local function datetime_menu()
  local m = ui.Menu(_("Date & time"))
  local function refresh(m)
    m:set_value(1, time_value("%H:%M"))
    m:set_value(2, time_value("%d.%m.%Y"))
    m:set_value(3, zone_name())
  end
  m:add("bell", _("Time"), "")
  m:add("list", _("Date"), "")
  m:add("gps", _("Zone"), "", zone_menu)
  m:add("refresh", _("Sync"), function(m) -- SNTP: до 5 с
    if wifi.state() ~= "connected" then return ui.notify(_("No network")) end
    ui.notify(_("Syncing…"), 1500)
    local off = time.sync("pool.ntp.org", 5)
    ui.notify(off and _("Time synced (%+.1f s)", off) or _("Sync failed"), 2500)
    refresh(m)
  end)
  refresh(m)
  m.on_show = refresh
  m.on_tick = refresh
  m.interval = 5000
  m:show()
end

return {icon = "bell", name = _("Date & time"), admin = true, open = datetime_menu}
