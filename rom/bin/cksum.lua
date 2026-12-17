-- @name    cksum
-- @desc    Print CRC-32 checksum and size
-- @author  nilka
-- @version 1.1

-- Команда оболонки (вбудована /rom/bin): cksum [FILE...]; без файлів або "-" — stdin.
local getopt = require("getopt")
local _o, files = getopt(arg, {usage = "cksum [FILE...]", desc = "CRC-32 (hex), size and name of each file"})
require("hashsum").main("cksum", "crc32", files, function(hex, size, name) return string.format("%s %d %s", hex, size, name) end)
