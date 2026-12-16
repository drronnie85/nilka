-- @name    bc
-- @desc    Arbitrary precision calculator
-- @author  nilka
-- @version 1.0

-- Команда оболонки (вбудована /rom/bin). Числа довільної довжини (у Lua тут лише 32 біти), scale — знаків після коми.
--   bc                    інтерактивно (quit або ^D — вихід)
--   echo "2^100" | bc     з конвеєра; bc FILE — з файлу; bc -e "1/3" — вираз
-- Є: + - * / % ^, порівняння, ( ), змінні, = += -= *= /= ++ --, sqrt(x), length(x), scale, last (або .),
-- "текст"; з -l — scale = 20 і s(x) c(x) a(x) l(x) e(x). Немає: if/while/define, ibase/obase.
local getopt = require("getopt")

-- ---------------------------------------------------------------- довгі цілі: масив по 4 цифри, молодші — першими
local B = 10000
local function trim(a)
    while #a > 0 and a[#a] == 0 do a[#a] = nil end
    return a
end
local function cmp(a, b)
    if #a ~= #b then return #a < #b and -1 or 1 end
    for i = #a, 1, -1 do
        if a[i] ~= b[i] then return a[i] < b[i] and -1 or 1 end
    end
    return 0
end
local function add(a, b)
    local r, c = {}, 0
    for i = 1, math.max(#a, #b) do
        local v = (a[i] or 0) + (b[i] or 0) + c
        c = v >= B and 1 or 0
        r[i] = v - c * B
    end
    if c > 0 then r[#r + 1] = c end
    return r
end
local function sub(a, b) -- a >= b
    local r, c = {}, 0
    for i = 1, #a do
        local v = a[i] - (b[i] or 0) - c
        c = v < 0 and 1 or 0
        r[i] = v + c * B
    end
    return trim(r)
end
local function mul(a, b)
    local r = {}
    for i = 1, #a + #b do r[i] = 0 end
    for i = 1, #a do
        local c, x = 0, a[i]
        for j = 1, #b do
            local v = r[i + j - 1] + x * b[j] + c
            c = v // B
            r[i + j - 1] = v % B
        end
        r[i + #b] = c
    end
    return trim(r)
end
local function small(a, m) return m == 0 and {} or mul(a, {m}) end
local function divmod(a, b)
    if #b == 1 then
        local q, r, d = {}, 0, b[1]
        for i = #a, 1, -1 do
            local v = r * B + a[i]
            q[i] = v // d
            r = v % d
        end
        return trim(q), r > 0 and {r} or {}
    end
    local q, r = {}, {}
    for i = #a, 1, -1 do
        table.insert(r, 1, a[i])
        trim(r)
        local lo, hi = 0, B - 1 -- найбільша цифра, за якої b * цифра <= r
        if cmp(r, b) < 0 then
            hi = 0
        else
            local top = (r[#b + 1] or 0) * B + (r[#b] or 0) -- оцінка за старшими розрядами звужує пошук
            lo, hi = math.max(0, top // (b[#b] + 1)), math.min(hi, top // b[#b])
        end
        while lo < hi do
            local m = (lo + hi + 1) // 2
            if cmp(small(b, m), r) <= 0 then lo = m else hi = m - 1 end
        end
        q[i] = lo
        if lo > 0 then r = sub(r, small(b, lo)) end
    end
    return trim(q), r
end
local function pow10(n)
    local r = {}
    for i = 1, n // 4 do r[i] = 0 end
    r[#r + 1] = math.tointeger(10 ^ (n % 4))
    return r
end
local function parseInt(s)
    local r = {}
    for i = #s, 1, -4 do r[#r + 1] = math.tointeger(tonumber(s:sub(math.max(1, i - 3), i))) end
    return trim(r)
end
local function digits(a)
    if #a == 0 then return "0" end
    local t = {tostring(a[#a])}
    for i = #a - 1, 1, -1 do t[#t + 1] = string.format("%04d", a[i]) end
    return table.concat(t)
end

-- ---------------------------------------------------------------- числа: {neg, m (ціле), s (знаків після коми)}
local MAX = 2000 -- межа scale і довжини степеня, щоб не з'їсти всю пам'ять
local scale = 0
local function num(m, s, neg) return {m = m, s = s, neg = neg and #m > 0 or false} end
local function int(i) return num(parseInt(tostring(math.abs(i))), 0, i < 0) end
local function rescale(a, s) -- до s знаків; зайві відкидаються (як у bc)
    if s == a.s then return a end
    if s > a.s then return num(mul(a.m, pow10(s - a.s)), s, a.neg) end
    return num((divmod(a.m, pow10(a.s - s))), s, a.neg)
end
local function compare(a, b)
    local s = math.max(a.s, b.s)
    a, b = rescale(a, s), rescale(b, s)
    if a.neg ~= b.neg then return a.neg and -1 or 1 end
    local c = cmp(a.m, b.m)
    return a.neg and -c or c
end
local function neg(a) return num(a.m, a.s, not a.neg) end
local function plus(a, b)
    local s = math.max(a.s, b.s)
    a, b = rescale(a, s), rescale(b, s)
    if a.neg == b.neg then return num(add(a.m, b.m), s, a.neg) end
    local c = cmp(a.m, b.m)
    if c == 0 then return num({}, s) end
    if c > 0 then return num(sub(a.m, b.m), s, a.neg) end
    return num(sub(b.m, a.m), s, b.neg)
end
local function minus(a, b) return plus(a, neg(b)) end
local function times(a, b, sc)
    local r = num(mul(a.m, b.m), a.s + b.s, a.neg ~= b.neg)
    return rescale(r, math.min(a.s + b.s, math.max(sc or scale, a.s, b.s)))
end
local function over(a, b, sc)
    if #b.m == 0 then error("divide by zero", 0) end
    sc = sc or scale
    local shift = sc + b.s - a.s
    local m, d = a.m, b.m
    if shift >= 0 then m = mul(m, pow10(shift)) else d = mul(d, pow10(-shift)) end
    return num((divmod(m, d)), sc, a.neg ~= b.neg)
end
local function modulo(a, b)
    local q = over(a, b)
    return rescale(minus(a, num(mul(q.m, b.m), q.s + b.s, q.neg ~= b.neg)), math.max(scale + b.s, a.s))
end
local function toint(a, what)
    local v = math.tointeger(tonumber(digits(rescale(a, 0).m)))
    if not v or #a.m > 4 then error(what .. " is too big", 0) end
    return a.neg and -v or v
end
local function power(a, b)
    local n = toint(b, "exponent")
    local k = math.abs(n)
    if k * #a.m * 4 > 20000 then error("the result is too long", 0) end
    local r, base, left = num({1}, 0), a, k
    while left > 0 do
        if left % 2 == 1 then r = num(mul(r.m, base.m), r.s + base.s, r.neg ~= base.neg) end
        left = left // 2
        if left > 0 then base = num(mul(base.m, base.m), base.s * 2) end
    end
    if n < 0 then return over(int(1), r) end
    return rescale(r, math.min(r.s, math.max(scale, a.s)))
end
local function sqrt(a)
    if a.neg then error("square root of a negative number", 0) end
    local s = math.max(scale, a.s)
    local m = mul(a.m, pow10(2 * s - a.s))
    if #m == 0 then return num({}, s) end
    local x = {} -- початкове — не менше за корінь, далі Ньютон лише зменшує
    for i = 1, (#m + 1) // 2 do x[i] = 0 end
    x[#x + 1] = 1
    while true do
        local y = divmod(add(x, (divmod(m, x))), {2})
        if cmp(y, x) >= 0 then return num(x, s) end
        x = y
    end
end
local function show(a)
    local d = digits(a.m)
    if a.s > 0 then
        d = string.rep("0", a.s - #d) .. d
        d = d:sub(1, #d - a.s) .. "." .. d:sub(-a.s)
    end
    return (a.neg and "-" or "") .. d
end
local function number(s)
    local i, f = s:match("^(%d*)%.?(%d*)$")
    return num(parseInt((i .. f):gsub("^0+", "")), #f)
end

-- ---------------------------------------------------------------- бібліотека -l: ряди з запасом знаків
local function small_enough(t) return #t.m == 0 end
local function exp(x)
    local sc = scale + 8
    local a, k = num(x.m, x.s), 0
    while compare(a, int(1)) > 0 do a, k = over(a, int(2), sc + k // 3 + 1), k + 1 end
    sc = sc + k
    local sum, t, n = plus(int(1), a), a, 1
    repeat
        n = n + 1
        t = over(times(t, a, sc), int(n), sc)
        sum = plus(sum, t)
    until small_enough(t)
    for _i = 1, k do sum = times(sum, sum, sc) end
    if x.neg then sum = over(int(1), sum, scale + 2) end
    return rescale(sum, scale)
end
local function ln(x)
    if x.neg or #x.m == 0 then error("logarithm of a number that is not positive", 0) end
    local save, f = scale, 1
    scale = scale + 8
    local two = int(2)
    while compare(x, two) >= 0 or compare(x, number("0.5")) <= 0 do x, f = sqrt(x), f * 2 end
    local sc = scale
    local y = over(minus(x, int(1)), plus(x, int(1)), sc) -- ln x = 2 (y + y^3/3 + ...)
    local y2, t, sum, n = times(y, y, sc), y, y, 1
    repeat
        n = n + 2
        t = times(t, y2, sc)
        local d = over(t, int(n), sc)
        sum = plus(sum, d)
    until small_enough(d)
    scale = save
    return rescale(times(sum, int(2 * f), sc), scale)
end
local function atan(x, sc)
    local want = sc or scale
    sc = want + 8
    local a, k = num(x.m, x.s), 0
    local save = scale
    scale = sc
    while compare(a, number("0.2")) > 0 do -- atan x = 2 atan(x / (1 + sqrt(1 + x^2)))
        a, k = over(a, plus(int(1), sqrt(plus(int(1), times(a, a, sc)))), sc), k + 1
    end
    scale = save
    local a2, t, sum, n = times(a, a, sc), a, a, 1
    repeat
        n = n + 2
        t = neg(times(t, a2, sc))
        local d = over(t, int(n), sc)
        sum = plus(sum, d)
    until small_enough(d)
    sum = times(sum, int(math.tointeger(2 ^ k)), sc)
    return rescale(num(sum.m, sum.s, x.neg), want)
end
local function sin(x, shift) -- shift — чверті оберту (cos x = sin(x + pi/2))
    local sc = scale + 8 + #digits(rescale(x, 0).m)
    local half = times(atan(int(1), sc + 4), int(2), sc + 4)
    if shift then x = plus(x, half) end
    local q = over(plus(num(x.m, x.s), over(half, int(2), sc)), half, 0) -- найближча чверть
    local r = minus(num(x.m, x.s), times(q, half, sc))
    local k = (#q.m > 0 and q.m[1] or 0) % 4
    local sum, t, n
    if k % 2 == 0 then sum, n = r, 1 else sum, n = int(1), 0 end
    local r2 = times(r, r, sc)
    t = sum
    repeat
        n = n + 2
        t = neg(over(times(t, r2, sc), int(n * (n - 1)), sc))
        sum = plus(sum, t)
    until small_enough(t)
    if k >= 2 then sum = neg(sum) end
    if x.neg then sum = neg(sum) end
    return rescale(sum, scale)
end

-- ---------------------------------------------------------------- розбір і обчислення
local vars, last = {}, int(0)
local funcs = {
    sqrt = sqrt,
    length = function(a) return int(#digits(a.m)) end,
}
local src, pos, tok, val

local function next_token()
    pos = src:find("[^ \t\r]", pos) or #src + 1
    if src:sub(pos, pos) == "#" then pos = src:find("\n", pos, true) or #src + 1 end
    local c = src:sub(pos, pos)
    if c == "" then tok, val = "eof", nil return end
    if c == "\n" or c == ";" then tok, val, pos = "end", nil, pos + 1 return end
    local s = src:match("^%d+%.?%d*", pos) or src:match("^%.%d+", pos)
    if s then tok, val, pos = "num", number(s), pos + #s return end
    if c == "." then tok, val, pos = "name", "last", pos + 1 return end
    s = src:match("^%a[%w_]*", pos)
    if s then tok, val, pos = "name", s, pos + #s return end
    if c == '"' then
        local e = src:find('"', pos + 1, true)
        if not e then error("unterminated string", 0) end
        tok, val, pos = "str", src:sub(pos + 1, e - 1), e + 1
        return
    end
    for n = 2, 1, -1 do
        local op = src:sub(pos, pos + n - 1)
        if (n == 2 and (" == != <= >= += -= *= /= %= ^= ++ -- "):find(" " .. op .. " ", 1, true))
            or (n == 1 and ("+-*/%^()=<>"):find(op, 1, true)) then
            tok, val, pos = op, nil, pos + n
            return
        end
    end
    error("unexpected '" .. c .. "'", 0)
end

local function get(name)
    if name == "scale" then return int(scale) end
    if name == "last" then return last end
    return vars[name] or int(0)
end
local function set(name, v)
    if name == "scale" then
        local n = toint(v, "scale")
        if n < 0 or n > MAX then error("scale must be 0.." .. MAX, 0) end
        scale = n
    elseif name == "last" then last = v
    else vars[name] = v end
    return v
end

local OPS = {["+"] = plus, ["-"] = minus, ["*"] = times, ["/"] = over, ["%"] = modulo, ["^"] = power}
local expr
local quiet -- присвоєння верхнього рівня не друкується

local function primary()
    local t, v = tok, val
    next_token()
    if t == "num" then return v end
    if t == "(" then
        local r = expr()
        if tok ~= ")" then error("')' expected", 0) end
        next_token()
        return r
    end
    if t == "++" or t == "--" then
        local name = val
        if tok ~= "name" then error("a variable is expected after " .. t, 0) end
        next_token()
        return set(name, plus(get(name), int(t == "++" and 1 or -1)))
    end
    if t == "name" then
        if tok == "(" then
            if not funcs[v] then error("unknown function " .. v .. (#v == 1 and " (try bc -l)" or ""), 0) end
            next_token()
            local x = expr()
            if tok ~= ")" then error("')' expected", 0) end
            next_token()
            return funcs[v](x)
        end
        if tok == "=" or (#tok == 2 and tok:sub(2) == "=" and OPS[tok:sub(1, 1)]) then
            local op = tok
            next_token()
            local x = expr()
            if op ~= "=" then x = OPS[op:sub(1, 1)](get(v), x) end
            return set(v, x), true
        end
        if tok == "++" or tok == "--" then
            local old = get(v)
            set(v, plus(old, int(tok == "++" and 1 or -1)))
            next_token()
            return old
        end
        return get(v)
    end
    error(t == "eof" and "unexpected end" or t == "end" and "unexpected end of line" or "unexpected '" .. t .. "'", 0)
end
local unary
local function pow()
    local a, assigned = primary()
    if tok == "^" then -- правоасоціативний
        next_token()
        return power(a, (unary()))
    end
    return a, assigned
end
function unary() -- як у bc: мінус сильніший за ^ (-2^2 = 4)
    if tok == "-" then
        next_token()
        local a = neg((primary()))
        if tok == "^" then
            next_token()
            return power(a, (unary()))
        end
        return a
    end
    return pow()
end
local function term_()
    local a, assigned = unary()
    while tok == "*" or tok == "/" or tok == "%" do
        local op = tok
        next_token()
        a, assigned = OPS[op](a, (unary())), nil
    end
    return a, assigned
end
local function sum_()
    local a, assigned = term_()
    while tok == "+" or tok == "-" do
        local op = tok
        next_token()
        a, assigned = OPS[op](a, (term_())), nil
    end
    return a, assigned
end
local REL = {["=="] = function(c) return c == 0 end, ["!="] = function(c) return c ~= 0 end, ["<"] = function(c) return c < 0 end,
    [">"] = function(c) return c > 0 end, ["<="] = function(c) return c <= 0 end, [">="] = function(c) return c >= 0 end}
function expr()
    local a, assigned = sum_()
    while REL[tok] do
        local f = REL[tok]
        next_token()
        a, assigned = int(f(compare(a, (sum_()))) and 1 or 0), nil
    end
    return a, assigned
end

local failed = false
-- Виконати текст; false — quit
local function run(text)
    src, pos = text, 1
    while true do
        local ok, err = pcall(function()
            next_token()
            while tok ~= "eof" do
                if tok == "end" then
                    next_token()
                elseif tok == "name" and (val == "quit" or val == "halt") then
                    quiet = "quit"
                    return
                elseif tok == "str" then
                    io.write(val)
                    next_token()
                else
                    local v, assigned = expr()
                    if tok ~= "end" and tok ~= "eof" then error("unexpected '" .. (val and type(val) == "string" and val or tok) .. "'", 0) end
                    if not assigned then
                        last = v
                        print(show(v))
                    end
                end
            end
        end)
        if quiet == "quit" then return false end
        if ok then return true end
        if tostring(err):find("interrupt") then error(err, 0) end
        failed = true
        io.stderr:write("bc: ", tostring(err), "\n")
        pos = src:find("\n", pos, true) -- решту рядка пропустити
        if not pos then return true end
    end
end

local opts, files = getopt(arg, {
    usage = "bc [-l] [-e EXPR] [FILE...]",
    desc = "Calculator with numbers of any length. scale=N - digits after the point",
    {"l", "mathlib", "scale=20 and s(x) c(x) a(x) l(x) e(x)"},
    {"e", "expression", "evaluate EXPR and exit", arg = "EXPR", multi = true},
    {"q", "quiet", "no greeting (for compatibility)"},
})
if opts.mathlib then
    scale = 20
    funcs.e, funcs.l, funcs.s, funcs.a = exp, ln, function(x) return sin(x) end, function(x) return atan(x) end
    funcs.c = function(x) return sin(num(x.m, x.s), true) end
end
for _i, f in ipairs(files) do
    local h, err = io.open(f, "r")
    if not h then
        io.stderr:write("bc: ", tostring(err), "\n")
        os.exit(1)
    end
    local t = h:read("a")
    h:close()
    if not run(t) then os.exit(0) end
end
for _i, e in ipairs(opts.expression) do
    if not run(e) then os.exit(0) end
end
if #opts.expression > 0 then os.exit(failed and 1 or 0) end
local input = term.stdin()
if input == "pipe" then
    run(io.read("a") or "")
    os.exit(failed and 1 or 0)
elseif input == "tty" then
    while true do
        local line = io.read("l")
        if not line or not run(line) then break end
    end
end
