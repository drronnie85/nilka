-- @name    screenshot
-- @desc    Save a screenshot as PNG
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin): screenshot [FILE.png] (за замовч. /home/screenshots/ДАТА_ЧАС.png)
local getopt = require("getopt")
local _o, a = getopt(arg, {usage = "screenshot [FILE.png]", desc = "Save the screen as PNG (default: /home/screenshots)", max = 1})
local p, err = sys.screenshot(a[1])
if not p then
    io.stderr:write("screenshot: ", tostring(err), "\n")
    os.exit(1)
end
print(p)
