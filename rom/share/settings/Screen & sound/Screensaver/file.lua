-- @type desklet
require "setting"
local function current() return screensaver.get().file end

return {
  icon = "image", name = _("File"),
  value = function() return current() == "" and _("none") or current():match("([^/]+)$") end,
  open = function()
    local exts = {"lua"}
    for _i, e in ipairs(wallpaper.image_exts) do exts[#exts + 1] = e end
    local cur = current()
    local m = ui.Menu(_("Screensaver"))
    m:add(cur == "" and "ok" or nil, _("None"), function()
      screensaver.set{file = ""}
      return true
    end)
    m:add(cur ~= "" and "ok" or nil, _("Choose file"), function()
      local p = ui.pick_file(_("Screensaver"), cur ~= "" and cur or nil, exts)
      if p then screensaver.set{file = p} end
      return p ~= nil
    end)
    if cur ~= "" then m:select(2) end
    m:show()
  end,
}
