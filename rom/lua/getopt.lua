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

-- Сам код — getoptimpl.lua: після розбору він скрипту вже не потрібен, тож у package.loaded не лишається.
local function impl()
    local m = require("getoptimpl")
    package.loaded.getoptimpl = nil
    return m
end

return setmetatable({}, {
    __call = function(_self, argv, spec) return impl().run(argv, spec) end,
    __index = function(_self, k) return impl()[k] end,
})
