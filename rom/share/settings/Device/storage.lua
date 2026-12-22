-- @type desklet
require "setting"
local function storage_menu()
  local m = ui.Menu(_("Storage"))
  for _i, v in ipairs({{"/sd", "SD"}, {"/flash", "Flash"}}) do
    local inf = fs.info(v[1])
    m:add("drive", v[2], inf and size_text(inf.free) or "\u{2014}", function() ui.open("volume", v[1]) end)
  end
  -- Домашня папка (/home): на /sd чи /flash; вміст не переноситься
  m:add("home", _("Folder"), fs.home(), function(m, i)
    local p = ui.pick_folder(_("Home folder"), fs.home())
    if not p then return end
    if not fs.set_home(p) then ui.notify(_("Only on /sd or /flash")) end
    m:set_value(i, fs.home())
  end)
  m:show()
end

return {
  icon = "sd", name = _("Storage"), admin = true, open = storage_menu,
  value = function()
    local inf = fs.info("/sd") or fs.info("/flash")
    return inf and size_text(inf.free) or ""
  end,
}
