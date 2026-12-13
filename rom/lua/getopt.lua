-- getopt — розбір аргументів командного рядка для Lua-команд (вбудована бібліотека, /rom/lua).
--
--   local getopt = require("getopt")
--   local opts, args = getopt(arg, {
--       usage = "copy [OPTIONS] SRC DST",               -- перший рядок довідки (ім'я програми — перше слово)
--       desc  = _("Copy files"),                         -- необов'язково
--       {"r", "recursive", _("copy folders too")},
--       {"o", "output", _("write to FILE"), arg = "FILE"},   -- з значенням: -o F, -oF, --output F, --output=F
--       {"v", "verbose", _("more output"), count = true},     -- -vvv -> 3
--       {"I", "include", _("add a path"), arg = "DIR", multi = true}, -- кілька разів -> список
--       {nil, "dry-run", _("only show")},                     -- лише довге (у opts — dry_run)
--       min = 2, max = 2,                                     -- скільки позиційних (необов'язково)
--   })
--   opts.recursive, opts.output, opts.verbose, opts.dry_run; args — позиційні ("--" — далі все позиційне)
--
-- Ключ у opts — довге ім'я (дефіси -> "_"), без нього — коротке. default = значення, якщо параметра нема.
-- -h / --help (якщо не зайняті) — довідка в stdout і os.exit(0). Помилка — повідомлення в stderr і os.exit(2).
-- getopt.parse(arg, spec) -> opts, args | nil, повідомлення — без виходу й довідки.

local M = {}

local UK = {
    ["unknown option %s"] = "невідомий параметр %s",
    ["option %s needs a value"] = "параметр %s потребує значення",
    ["option %s takes no value"] = "параметр %s не має значення",
    ["too few arguments"] = "замало аргументів",
    ["too many arguments"] = "забагато аргументів",
    ["show this help"] = "показати цю довідку",
    ["Try '%s --help'."] = "Див. '%s --help'.",
    ["usage: %s"] = "використання: %s",
}

local function tr(s, ...)
    if nilka and nilka.lang == "uk" and UK[s] then s = UK[s] end
    if select("#", ...) > 0 then return s:format(...) end
    return s
end

local function keyOf(o)
    return (o[2] or o[1]):gsub("-", "_")
end

local function progName(spec, argv)
    if spec.usage then return spec.usage:match("^(%S+)") end
    local p = argv and argv[0] or "lua"
    return (p:match("([^/]+)$") or p):gsub("%.lua$", "")
end

local function hasHelp(spec)
    for _i, o in ipairs(spec) do
        if o[1] == "h" or o[2] == "help" then return true end
    end
    return false
end

function M.parse(argv, spec)
    argv = argv or {}
    local opts, args = {}, {}
    local short, long = {}, {}
    for _i, o in ipairs(spec) do
        if o[1] then short[o[1]] = o end
        if o[2] then long[o[2]] = o end
        if o.multi then opts[keyOf(o)] = {} end
    end
    local autoHelp = not hasHelp(spec)
    if autoHelp then
        local h = {"h", "help", tr("show this help"), help = true}
        short.h, long.help = h, h
    end

    local function set(o, name, value)
        if o.help then opts.help = true return end
        local k = keyOf(o)
        if o.arg then
            if o.multi then table.insert(opts[k], value) else opts[k] = value end
        elseif o.count then
            opts[k] = (opts[k] or 0) + 1
        else
            opts[k] = true
        end
    end

    local i, n = 1, #argv
    while i <= n do
        local a = argv[i]
        if a == "--" then
            for j = i + 1, n do args[#args + 1] = argv[j] end
            break
        elseif a:sub(1, 2) == "--" then
            local name, value = a:match("^%-%-([^=]+)=(.*)$")
            name = name or a:sub(3)
            local o = long[name]
            if not o then return nil, tr("unknown option %s", "--" .. name) end
            if o.arg then
                if not value then
                    i = i + 1
                    value = argv[i]
                    if value == nil then return nil, tr("option %s needs a value", "--" .. name) end
                end
            elseif value then
                return nil, tr("option %s takes no value", "--" .. name)
            end
            set(o, name, value)
        elseif a:sub(1, 1) == "-" and #a > 1 then
            local k = 2
            while k <= #a do
                local c = a:sub(k, k)
                local o = short[c]
                if not o then return nil, tr("unknown option %s", "-" .. c) end
                if o.arg then
                    local value = a:sub(k + 1)
                    if value == "" then
                        i = i + 1
                        value = argv[i]
                        if value == nil then return nil, tr("option %s needs a value", "-" .. c) end
                    end
                    set(o, c, value)
                    break
                end
                set(o, c)
                k = k + 1
            end
        else
            args[#args + 1] = a
        end
        i = i + 1
    end

    for _i, o in ipairs(spec) do
        local k = keyOf(o)
        if opts[k] == nil and o.default ~= nil then opts[k] = o.default end
    end
    if not opts.help then
        if spec.min and #args < spec.min then return nil, tr("too few arguments") end
        if spec.max and #args > spec.max then return nil, tr("too many arguments") end
    end
    return opts, args
end

-- Текст довідки
function M.help(spec, argv)
    local lines = {}
    lines[#lines + 1] = tr("usage: %s", spec.usage or (progName(spec, argv) .. " [OPTIONS]"))
    if spec.desc then lines[#lines + 1] = spec.desc end
    local rows = {}
    local list = {}
    for _i, o in ipairs(spec) do list[#list + 1] = o end
    if not hasHelp(spec) then list[#list + 1] = {"h", "help", tr("show this help")} end
    local width = 0
    for _i, o in ipairs(list) do
        local left = (o[1] and ("-" .. o[1]) or "  ") .. (o[1] and o[2] and ", " or (o[2] and "  " or ""))
            .. (o[2] and ("--" .. o[2]) or "")
        if o.arg then left = left .. (o[2] and "=" or " ") .. o.arg end
        rows[#rows + 1] = {left, o[3] or ""}
        width = math.max(width, utf8.len(left) or #left)
    end
    if #rows > 0 then lines[#lines + 1] = "" end
    for _i, r in ipairs(rows) do
        lines[#lines + 1] = "  " .. r[1] .. string.rep(" ", width - (utf8.len(r[1]) or #r[1]) + 2) .. r[2]
    end
    return table.concat(lines, "\n") .. "\n"
end

-- getopt(arg, spec): помилка — stderr + exit 2, --help — довідка + exit 0
setmetatable(M, {__call = function(_self, argv, spec)
    local opts, args = M.parse(argv, spec)
    if not opts then
        local p = progName(spec, argv)
        io.stderr:write(p, ": ", args, "\n", tr("Try '%s --help'.", p), "\n")
        os.exit(2)
    end
    if opts.help and not hasHelp(spec) then
        io.write(M.help(spec, argv))
        os.exit(0)
    end
    return opts, args
end})

return M
