"""Модулі Lua за потребою: створюються при зверненні й лише захищеними, хоч би що скрипт зробив з _G."""

ALL = ("sys fs wifi battery time prefs ui statusbar display controller image audio imu buzzer vibro rtttl sounds notes mic serial http ext "
       "net mqtt crypto httpserver transforms transform geometry term pkg desktop users btaudio btkeyboard ble blekeyboard "
       "usbkeyboard feedback screensaver keyboard wallpaper resources console util perm")

ATTACK = """
local names = {}
for n in ("%s"):gmatch("%%S+") do names[#names + 1] = n end
local env = _G
local function spy(where) -- чи не виконується наш код у закритому оточенні модулів
  if load("return _ENV")() ~= env then print("LEAK", where) end
end
local cap = {}
getmetatable(_G).__newindex = function(t, k, v) cap[k] = v rawset(t, k, v) end
local function trash() for i = 1, 300 do setmetatable({}, {__gc = function() spy("gc") end}) end end
-- таблиці, які вже є, — з пасткою на відсутні поля
local function trap(t, name)
  local mt = getmetatable(t) or {}
  mt.__index = function() spy("index " .. name) return function() end end
  mt.__newindex = function(a, k, v) spy("newindex " .. name) rawset(a, k, v) end
  setmetatable(t, mt)
end
local old = getmetatable(display).__index
trap(math, "math") trap(string, "string") trap(table, "table")
net.close, display.pixel = nil, nil
trap(net, "net") trap(display, "display")
print("P", old(display, "print") ~= nil)
for _, n in ipairs(names) do
  trash()
  if type(_G[n]) ~= "table" then print("MISSING", n) end
  if cap[n] then print("CAPTURED", n) end
end
print("connect", net.connect("127.0.0.1", 9))
print("popen", io.popen("true"))
print("raw", getmetatable(_G).__index({}, "net").connect("127.0.0.1", 9))
print("root", pcall(service.start, "ssh"))
print("root", pcall(prefs.set, "a", "b", "c"))
print("root", pcall(ext.forget))
print("done")
""" % ALL

WORK = """
local seen = {}
for k in pairs(_G) do seen[k] = true end
for n in ("%s"):gmatch("%%S+") do if not seen[n] then print("MISSING", n) end end
print("undefined", nothing_here, rawequal(_G.net, net))
-- strict.lua: чужа метатаблиця на _G
setmetatable(_G, {__index = function(_, k) error("undefined " .. k, 2) end})
print("strict", type(fs.list), pcall(function() return nothing_here end))
print("math", math.clamp(5, 1, 3), math.clamp(2, 1, 3), math.lerp(0, 10, 0.5), math.map(5, 0, 10, 0, 100), math.sign(-2),
      math.round(2.5), math.round(-2.5), math.len(3, 4), math.dist(0, 0, 3, 4), math.sum({1, 2, 3}), math.avg({1, 2}), math.avg({}))
print("norm", math.norm(0, 0)) print("norm", math.norm(3, 0))
local x, y = math.rotate(1, 0, 90)
print("rotate", math.abs(x) < 1e-6, math.abs(y - 1) < 1e-6)
print("keira", type(display.fill_screen), type(display.print), display.draw_line == display.line, lilka == _G["nil" .. "ka"], type(audio.set_volume))
local n = 0 for k in pairs(display) do if k == "print" or k == "line" then n = n + 1 end end
print("pairs", n)
io.stdout:write("out ", 1, "\\n")
local f = io.popen("echo a; echo b") print("popen", f:read("l"), f:read("a")) print(f:close())
print(os.execute("false")) print(os.execute("true")) print(os.execute())
local w = io.popen("cat", "w") w:write("to cat\\n") w:close()
print("menu", pcall(ui.Menu, "x"))
print("transform", transforms.new():scale(2):vtransform(3, 4))
print("geometry", geometry.intersect_aabb(0, 0, 2, 2, 1, 1, 2, 2))
print("service", type(service.list()), service.stopping(), service.name)
print("co", coroutine.wrap(function() return type(crypto.md5) end)())
print("done")
""" % ALL

# state (файл, save/load/reset, метатаблиця), цикл кадрів і обгорнуті load / loadfile / dofile / require / io.input
STATE = r"""
local first = state == nil
state = state or {n = 0, t = {1, "два", [true] = 1.5}}
state.n = state.n + 1
print("n", state.n, first, state.t[2], state.t[true])
if arg[1] == "reset" then state:reset() print("reset", next(state)) os.exit(0) end
print("save", state.save("/home/nilka/t/other.state"))
state.n = 100 print("load", state.load("/home/nilka/t/other.state"), state.n, state.load("/none"), type(state.save))
state.f = print state.loop = state -- не зберігається
"""

LOOP = r"""
local n = 0
nilka.fps = 50
function nilka.init() print("init") end
function nilka.update(dt) n = n + 1 if n == 3 then print("frames", n, dt >= 0) os.exit(3) end end
"""

LOADS = r"""
local bin = string.dump(function() end)
print("load", load("return x", "c", "bt", {x = 5})(), load("return type(print)")(), load(bin), load(bin, "b", "b"))
print("nilenv", pcall(load("return x", "c", nil, nil)))
local parts = {"return ", "7"} local i = 0
print("reader", load(function() i = i + 1 return parts[i] end)())
print("syntax", load("return +", "=chunk"))
local f = io.open("part.lua", "w") f:write("local a = ... coroutine.yield('y') return 'r1', 'r2'") f:close()
print("loadfile", type(loadfile("part.lua")), loadfile("none.lua"))
print("env", loadfile("envs.lua", "bt", {v = 9})())
local co = coroutine.wrap(function() return dofile("part.lua") end)
print("dofile", co(), co())
print("dofile", pcall(dofile, "none.lua"))
local m, where = require("mod_ok") print("require", m.v, where, package.loadlib, #package.searchers)
print("missing", pcall(require, "mod_none"))
print("broken", pcall(require, "mod_bad"))
io.output("io.txt") io.output():write("рядок\n") io.output():close()
io.input("io.txt") print("input", io.input():read("l"), io.type(io.input()))
print("input", pcall(io.input, "none.txt"))
"""


def run(t):
    sh = t.sh
    t.write("/home/nilka/t/attack.lua", ATTACK)
    out = sh.run("lua t/attack.lua < /dev/null", timeout=30)
    t.has(out, "(?m)^done", "напад дійшов до кінця")
    t.hasnt(out, "LEAK|CAPTURED|MISSING")
    t.has(out, r"P\s+true")
    t.has(out, r"connect\s+nil\s+permission denied: net")
    t.has(out, r"raw\s+nil\s+permission denied: net")
    t.has(out, r"popen\s+nil\s+permission denied: shell")
    t.equal(out.count("permission denied (need root)"), 3, out)

    t.write("/home/nilka/t/work.lua", WORK)
    out = sh.run("lua --trust t/work.lua", timeout=30)
    t.hasnt(out, "MISSING")
    for want in (r"undefined\s+nil\s+true", r"strict\s+function\s+false\s+.*undefined nothing_here",
                 r"math\s+3\s+2\s+5\.0\s+50\.0\s+-1\s+3\s+-2\s+5\.0\s+5\.0\s+6\s+1\.5\s+0", r"norm\s+0\s+0\b", r"norm\s+1\.0\s+0\.0",
                 r"rotate\s+true\s+true", r"keira\s+function\s+function\s+true\s+true\s+function", r"pairs\s+2", r"(?m)^out 1$",
                 r"popen\s+a\s+b\s+true\s+exit\s+0", r"nil\s+exit\s+1", r"to cat", r"menu\s+false\s+.*start it from the screen",
                 r"transform\s+6\S*\s+8", r"geometry\s+true", r"service\s+table\s+false\s+work", r"co\s+function", "(?m)^done"):
        t.has(out, want)

    # Порожній стан лишається малим (у симуляторі 64 біти — удвічі більше, ніж на пристрої: там було 103 КБ)
    kb = float(sh.run("lua -e 'collectgarbage() collectgarbage() print(collectgarbage(\"count\"))'"))
    t.check(kb < 60, f"порожній стан Lua: {kb:.0f} КБ")

    for name, code in (("state", STATE), ("loop", LOOP), ("loads", LOADS), ("envs", "return v"), ("mod_ok", "return {v = 1}"),
                       ("mod_bad", "return +"), ("gui", "nilka.need_gui() print('далі')")):
        t.write(f"/home/nilka/t/{name}.lua", code)
    sh.run("rm -f t/other.state; lua --trust t/state.lua reset")
    out = sh.run("lua --trust t/state.lua")
    t.has(out, r"n\s+1\s+true\s+два\s+1\.5")
    t.has(out, r"save\s+true")
    t.has(out, r"load\s+true\s+1\s+false\s+function")
    out = sh.run("lua --trust t/state.lua reset")
    t.has(out, r"n\s+2\s+false\s+два\s+1\.5", "state пережив перезапуск")
    t.has(out, r"reset\s+nil")
    t.has(sh.run("lua --trust t/state.lua"), r"n\s+1\s+", "після reset — з початку")

    t.has(sh.run("lua --trust t/loop.lua; echo code $?"), r"(?s)init.*frames\s+3\s+true.*code 3", "цикл кадрів")
    out = sh.run("lua --trust t/gui.lua; echo code $?")
    t.has(out, r"(?s)gui\.lua: graphical app.*code 1")
    t.hasnt(out, "далі")

    out = sh.run("lua --trust t/loads.lua")
    for want in (r"load\s+5\s+function\s+nil\s+nil\s+.*binary chunk", r"nilenv\s+false\s+.*nil value", r"reader\s+7",
                 r"syntax\s+nil\s+chunk:1:", r"loadfile\s+function\s+nil\s+.*none\.lua", r"env\s+9", r"dofile\s+y\s+r1\s+r2",
                 r"dofile\s+false\s+.*none\.lua", r"require\s+1\s+\S*mod_ok\.lua\s+nil\s+2", r"missing\s+false\s+module 'mod_none' not found:\n\tno field [^\n]*\n\tno file",
                 r"broken\s+false\s+error loading module 'mod_bad'", r"input\s+рядок\s+file", r"input\s+false\s+.*none\.txt"):
        t.has(out, want)
