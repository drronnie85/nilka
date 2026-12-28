-- @type desklet
require "setting"
-- Відновити з вибраного архіву: скидання + архів + перезапуск; модальна консоль, як у скидання
local function quote(s) return "'" .. s:gsub("'", "'\\''") .. "'" end

return {
  icon = "download", name = _("Restore"), admin = true,
  open = function()
    local dir = fs.is_dir("/sd/backup") and "/sd/backup" or (fs.is_dir("/flash/backup") and "/flash/backup" or nil)
    local p = ui.pick_file(_("Restore"), dir, {"zip"})
    if not p then return end
    if ui.ask(_("Restore from backup?"), _("Apps, users and all files in /home will be replaced. The device will reboot"), false) then
      ui.console("restore -y -v -r " .. quote(p))
    end
  end,
}
