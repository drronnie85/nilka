-- @type desklet
require "setting"
-- Резервна копія (команда backup): створити / відновити з вибраного архіву (скидання + архів + перезапуск)
local function backup_menu()
  local m = ui.Menu(_("Backup"))
  local function quote(s) return "'" .. s:gsub("'", "'\\''") .. "'" end
  m:add("save", _("Create backup"), function()
    ui.notify(_("Creating backup..."), 60000)
    local ok = os.execute("backup -q")
    ui.notify(ok and _("Backup created") or _("Backup failed"))
  end)
  m:add("download", _("Restore"), function()
    local dir = fs.is_dir("/sd/backup") and "/sd/backup" or (fs.is_dir("/flash/backup") and "/flash/backup" or nil)
    local p = ui.pick_file(_("Restore"), dir, {"zip"})
    if not p then return end
    if ui.ask(_("Restore from backup?"), _("Apps, users and all files in /home will be replaced. The device will reboot"), false) then
      ui.notify(_("Restoring..."), 600000)
      if not os.execute("restore -y -r " .. quote(p)) then ui.notify(_("Restore failed")) end
    end
  end)
  m:show()
end

return {icon = "save", name = _("Backup"), admin = true, open = backup_menu}
