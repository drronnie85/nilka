-- @name    lscpu
-- @desc    CPU and memory information
-- @author  nilka
-- @version 1.0

local function mib(n)
    if n >= 1024 * 1024 then return string.format("%g MiB", math.floor(n / 1024 / 1024 * 10 + 0.5) / 10) end
    return string.format("%d KiB", n // 1024)
end
local i = sys.info()
print(string.format("Model name:   %s", i.chip))
print(string.format("CPU(s):       %d", i.cores))
if i.mhz and i.mhz > 0 then print(string.format("CPU MHz:      %d", i.mhz)) end
if i.flash and i.flash > 0 then print("Flash:        " .. mib(i.flash)) end
if i.psram and i.psram > 0 then print("PSRAM:        " .. mib(i.psram)) end
print(string.format("RAM:          %d KiB", i.heap_total // 1024))
