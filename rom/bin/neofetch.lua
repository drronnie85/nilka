-- @name    neofetch
-- @desc    System information with a logo
-- @author  nilka
-- @version 1.0

local i = sys.info()
local h = sys.heap()
local up = sys.millis() // 1000
local lines = {
    i.os .. "@" .. i.board,
    "OS:      " .. i.os .. " " .. i.version,
    "Host:    " .. i.board,
    "Kernel:  LVGL " .. i.lvgl .. ", " .. i.compiler,
    string.format("Uptime:  %dh %02dm %02ds", up // 3600, up // 60 % 60, up % 60),
    "CPU:     " .. i.chip .. " x" .. i.cores .. ((i.mhz or 0) > 0 and (" @ " .. i.mhz .. " MHz") or ""),
    string.format("Memory:  %d / %d KiB", (h.ram.total - h.ram.free) // 1024, h.ram.total // 1024),
    string.format("PSRAM:   %d / %d KiB", (h.psram.total - h.psram.free) // 1024, h.psram.total // 1024),
    string.format("Display: %dx%d%s", i.width, i.height, i.round and " round" or ""),
    "Input:   " .. sys.inputs(),
}
local LOGO = {[[   .-"""-.  ]], [[  /  _ _  \ ]], [[ |  (o o)  |]], [[ |   \_/   |]], [[  \       / ]], [[   '-...-'  ]]}
for k, l in ipairs(lines) do print((LOGO[k] or "            ") .. "  " .. l) end
