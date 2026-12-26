"""Пакети й сервіси: працюють від service, спільні налаштування, чужий користувач — ні."""

APP = """-- @name svct
-- @config val text "Val" default=A
if arg[1] == "set" then print(sys.set_app_config("/usr/apps/svct/svct.lua", "val", arg[2])) return end
while not service.stopping() do
  service.set_status(users.current() .. " " .. tostring(sys.app_config("/usr/apps/svct/svct.lua").val))
  sys.sleep(200)
end
"""
INSTALL = 'return { name="%s", version="1.0", main="svct.lua", services={{name="%s", script="svct.lua", args="--service"%s}} }'


def run(t):
    sh = t.sh
    bad = t.package("person", INSTALL % ("person", "person", ', user="nilka"'), {"svct.lua": APP})
    t.has(sh.sudo(f"pkg install -f {bad}"), 'only "root"', "сервіс від людини")
    sh.sudo("pkg install -f " + t.package("svct", INSTALL % ("svct", "svct", ""), {"svct.lua": APP}))
    status = lambda: sh.run("service svct status")
    seen = []
    try:
        t.wait(lambda: seen.append(status()) or "service A" in seen[-1], "сервіс працює від service")
    except Exception as e:  # зрідка бувало на Knob — показати, що саме відповідав
        raise type(e)(f"{e}\n{seen[0]}\n---\n{seen[-1]}") from None
    t.has(status(), r"User:\s+service")

    app = "/usr/apps/svct/svct.lua"
    sh.run(f"lua {app} set B")
    t.wait(lambda: "service B" in status(), "сервіс бачить зміну адміністратора")
    t.lua('users.add("eve") users.set_password("eve", "eve")')
    t.has(t.login("eve", "eve").run(f"lua {app} set C"), "permission denied")
    t.has(status(), "service B")

    t.write("/flash/lua/u.lua", "while not service.stopping() do sys.sleep(200) end")
    sh.sudo("service add -u eve /flash/lua/u.lua")
    sh.sudo("userdel eve")
    sh.sudo("service u restart")
    t.wait(lambda: "unknown user eve" in sh.run("service u status"), "сервіс видаленого користувача стоїть")
    sh.sudo("service remove u")
    sh.sudo("pkg purge svct")  # разом із val: інакше наступний прогін на пристрої почав би з B
    t.hasnt(sh.run("service"), "svct")
