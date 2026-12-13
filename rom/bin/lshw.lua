-- @name    lshw
-- @desc    Hardware summary
-- @author  nilka
-- @version 1.0

local i = sys.info()
print("board     " .. i.board)
print("cpu       " .. i.chip .. ", " .. i.cores .. " cores" .. ((i.mhz or 0) > 0 and (", " .. i.mhz .. " MHz") or ""))
print(string.format("display   %dx%d%s", i.width, i.height, i.round and " round" or ""))
print("input     " .. sys.inputs())
print("audio     " .. sys.audio())
if i.mac ~= "" then print("network   wifi " .. i.mac) end
print("storage   flash" .. (i.sd and ", sd" or ""))
if i.reset_reason ~= "" then print("reset     " .. i.reset_reason) end
