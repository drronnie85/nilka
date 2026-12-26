"""Бракує пам'яті — зрозуміла відмова, а не падіння; звільнилась — усе працює далі."""

ERRORS_EXPECTED = True


def run(t):
    sh = t.sh
    app = 'ui.launch("/rom/apps/about/about.lua")'
    for ram, psram, what in ((15, 5000, "внутрішня"), (100, 250, "PSRAM")):
        t.sim(f"ram {ram} {psram}")
        t.lua(app)  # команді вистачає меншого запасу
        t.see("about.lua: (out of memory|бракує пам)", 5)
        t.gone("about.lua: (out of memory|бракує пам)", 10)
        t.sim("ram 0 0")
        t.lua(app)
        t.see("^(About|Про пристрій)")
        t.back()

    t.write("/flash/lua/m.lua", "while not service.stopping() do service.set_status('up') sys.sleep(100) end")
    sh.sudo("service add -u nilka /flash/lua/m.lua")
    sh.sudo("service m stop")
    t.sim("ram 5 5000")
    t.has(sh.run("lua -e 'print(1)'"), "out of memory", "команда")
    t.has(sh.run("free"), "RAM", "вбудовані команди працюють")
    t.sim("ram 12 5000")  # команді ще досить (service — теж Lua), сервісу — вже ні
    sh.sudo("service m start")
    t.wait(lambda: "ailed" in sh.run("service m status"), "сервіс не запустився")
    t.sim("ram 0 0")
    t.has(sh.run("lua -e 'print(1)'"), "(?m)^1$")
    sh.sudo("service m restart")
    t.wait(lambda: "up" in sh.run("service m status"), "сервіс працює")
    sh.sudo("service remove m")
    t.has(t.sh.run("dmesg | grep 'not started'"), "need 20 / 8")
