-- termui — спільне для повноекранних консольних програм (less, nano): UTF-8, табуляції, обрізання, запит унизу.
--   local tu = require("termui")
--   tu.next(s, i), tu.prev(s, i) — межі символів UTF-8 (i — байт, 1-based; позиція курсора — перед байтом i)
--   tu.col(s, upto) — видима ширина s[1..upto-1] (табуляція — до кратного 4)
--   tu.clip(s, off, w) — частина рядка з видимого стовпця off шириною w
--   tu.prompt(row, question) -> відповідь | nil (Esc / ^C) — рядок запиту на row
--   tu.lines(text) -> {рядки}, кінцевий \n був
local M = {}

function M.next(s, i)
    if i > #s then return #s + 1 end
    i = i + 1
    while i <= #s do
        local b = s:byte(i)
        if b < 0x80 or b >= 0xC0 then break end
        i = i + 1
    end
    return i
end

function M.prev(s, i)
    if i <= 1 then return 1 end
    i = i - 1
    while i > 1 do
        local b = s:byte(i)
        if b < 0x80 or b >= 0xC0 then break end
        i = i - 1
    end
    return i
end

function M.col(s, upto)
    local c, i = 0, 1
    while i < upto and i <= #s do
        if s:byte(i) == 9 then c = (c // 4 + 1) * 4 else c = c + 1 end
        i = M.next(s, i)
    end
    return c
end

function M.clip(s, off, w)
    local r, c, i = {}, 0, 1
    while i <= #s do
        local j = M.next(s, i)
        if s:byte(i) == 9 then
            local n = (c // 4 + 1) * 4
            while c < n do
                if c >= off and c < off + w then r[#r + 1] = " " end
                c = c + 1
            end
        else
            if c >= off and c < off + w then r[#r + 1] = s:sub(i, j - 1) end
            c = c + 1
            if c >= off + w then break end
        end
        i = j
    end
    return table.concat(r)
end

function M.prompt(row, q)
    local ans = ""
    while true do
        term.write(string.format("\27[%d;1H\27[7m%s\27[0m %s\27[K", row, q, ans))
        local k = term.getkey()
        if k == "enter" then return ans end
        if k == nil or k == "esc" or k == "ctrl+c" then return nil end
        if k == "backspace" then
            if #ans > 0 then ans = ans:sub(1, M.prev(ans, #ans + 1) - 1) end
        elseif #k == 1 and k:byte() >= 32 or #k > 1 and k:byte() >= 0xC0 then
            ans = ans .. k
        end
    end
end

function M.lines(text)
    local t = {}
    for l in (text .. "\n"):gmatch("(.-)\r?\n") do t[#t + 1] = l end
    local nl = text:sub(-1) == "\n"
    if nl then t[#t] = nil end
    return t, nl
end

-- Друкований символ-клавіша (не назва: "up", "ctrl+x"...)
function M.char(k)
    return k ~= nil and (#k == 1 and k:byte() >= 32 and k:byte() ~= 127 or #k > 1 and k:byte() >= 0xC0)
end

return M
