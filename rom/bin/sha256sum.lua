-- @name    sha256sum
-- @desc    Print SHA-256 checksums
-- @author  nilka
-- @version 1.1

-- Команда оболонки (вбудована /rom/bin): sha256sum [FILE...]; без файлів або "-" — stdin.
local getopt = require("getopt")
local _o, files = getopt(arg, {usage = "sha256sum [FILE...]", desc = "Print SHA-256 checksums"})
require("hashsum").main("sha256sum", "sha256", files, function(hex, _size, name) return hex .. "  " .. name end)
