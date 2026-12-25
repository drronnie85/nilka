"""Пакети: оновлення, remove лишає дані, purge стирає, залежності, пошкоджений архів, конфлікти."""

APP = """state = state or {}
if arg[1] == "save" then state.n = (state.n or 0) + 1 end
print("n=" .. tostring(state.n), "v%s")
"""


def spec(name, version, more=""):
    return f'return {{ name="{name}", version="{version}", main="{name}.lua"{more} }}'


def run(t):
    sh = t.sh
    app = "/usr/apps/pk/pk.lua"
    sh.sudo("pkg install -f " + t.package("pk", spec("pk", "1.0"), {"pk.lua": APP % 1, "old.txt": "old"}))
    t.has(sh.run("pkg list"), r"pk\s+1\.0")
    sh.run(f"lua {app} save")
    t.has(sh.run(f"lua {app}"), r"n=1\s+v1")
    t.has(sh.run("pkg files pk"), "old.txt")
    t.has(sh.run(f"pkg owner {app}"), "pk")

    sh.sudo("pkg install -f " + t.package("pk", spec("pk", "1.1"), {"pk.lua": APP % 2}))
    t.has(sh.run(f"lua {app}"), r"n=1\s+v2", "дані пережили оновлення")
    t.equal(t.read("/sd/usr/apps/pk/old.txt"), None, "старий файл прибрано")

    sh.sudo("pkg remove pk")
    t.check(not t.path("/sd/usr/apps/pk").exists(), "папки пакета немає")
    sh.sudo("pkg install -f /sd/pk.zip")
    t.has(sh.run(f"lua {app}"), "n=1", "remove лишає дані")
    data = lambda: [p for p in t.path("/home/nilka").rglob("*") if "pk" in p.name.lower() and "appdata" in str(p)]
    t.check(data(), "дані в appdata")
    sh.sudo("pkg purge pk")
    t.equal(data(), [], "purge стирає дані")

    # Залежності
    lib = t.package("lib", spec("lib", "1.0"), {"lib.lua": "return 1"})
    use = t.package("use", spec("use", "1.0", ', depends={"lib>=1.0"}'), {"use.lua": "print(1)"})
    t.has(sh.sudo(f"pkg install {use}", 40), "(?i)lib", "без залежності")
    t.hasnt(sh.run("pkg list"), r"(?m)^use\b")
    sh.sudo(f"pkg install -f {lib}")
    sh.sudo(f"pkg install {use}")
    t.has(sh.run("pkg list"), r"(?m)^use\b")
    t.has(sh.sudo("pkg remove lib"), "use", "lib потрібна use")
    t.has(sh.run("pkg list"), r"(?m)^lib\b")
    sh.sudo("pkg remove -f lib")
    t.hasnt(sh.run("pkg list"), r"(?m)^lib\b")

    # Пошкоджене не ставиться й нічого не лишає
    whole = t.path(lib).read_bytes()
    t.write("/sd/cut.zip", whole[:-30])
    t.has(sh.sudo("pkg install -f /sd/cut.zip"), "pkg: ")
    sh.sudo("pkg install -f " + t.package("evil", spec("evil", "1.0"), {"../../../etc/hack": "x", "evil.lua": ""}))
    t.equal(t.read("/sd/etc/hack"), None, "шлях угору з архіву")
    t.has(sh.sudo("pkg install -f " + t.package("err", "error('boom')", {})), "boom")
    t.has(sh.sudo("pkg install -f " + t.package("bad", spec("../x", "1.0"), {"x.lua": ""})), "pkg: ")
    t.has(sh.run("pkg remove use"), "denied|root", "не root")
    t.has(sh.run("pkg list"), r"(?m)^use\b")
