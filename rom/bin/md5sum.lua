-- @name    md5sum
-- @desc    Print MD5 checksums
-- @author  nilka
-- @version 1.1

-- Команда оболонки (вбудована /rom/bin): md5sum [FILE...]; без файлів або "-" — stdin.
local getopt = require("getopt")
local _o, files = getopt(arg, {usage = "md5sum [FILE...]", desc = "Print MD5 checksums"})
require("hashsum").main("md5sum", "md5", files, function(hex, _size, name) return hex .. "  " .. name end)
