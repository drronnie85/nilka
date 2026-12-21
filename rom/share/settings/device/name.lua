-- <ім'я>.local у мережі й запрошення оболонки (за замовчуванням — з MAC)
return {
  icon = "edit", name = _("Name"), admin = true,
  value = function() return wifi.hostname() end,
  open = function(m, i)
    local v = ui.input(_("Device name"), wifi.hostname(), "plain")
    if not v then return end
    local h = v:lower():gsub("[^a-z0-9%-]", ""):gsub("^%-+", ""):gsub("%-+$", ""):sub(1, 32)
    if not wifi.set_hostname(h == wifi.default_hostname() and "" or h) then ui.notify(_("Invalid name")) end
    m:set_value(i, wifi.hostname())
  end,
}
