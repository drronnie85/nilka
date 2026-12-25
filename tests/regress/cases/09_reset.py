"""Скидання: зникає все, крім медіа; -k лишає WiFi; після перезапуску — новий пристрій."""


def fill(t):
    t.lua('users.add("bob") users.set_password("nilka", "changed")')
    t.sessions["nilka"].password = "changed"
    t.write("/home/nilka/a.txt", "1")
    t.write("/sd/music/a.txt", "music")
    t.write("/sd/etc/crontab", "0 3 * * * echo hi\n")
    t.write("/flash/lua/mine.lua", "print(1)")
    t.write("/flash/usr/old.txt", "rest")
    for k in ("wifi ssid1 net", "ui theme light", "foo bar 1"):
        t.sh.sudo("prefs set " + k)


def run(t):
    sh = t.sh
    fill(t)
    before = t.read("/sd/etc/shadow")
    out = sh.sudo("reset -n -k")
    t.has(out, "/sd/home/nilka")
    t.equal(t.read("/sd/etc/shadow"), before, "-n нічого не змінює")
    t.equal(t.read("/home/nilka/a.txt"), "1")
    sh._send("sudo reset")
    sh._until(__import__("re").compile("Type yes: $"), 10)
    sh._send("no")
    t.has(sh._until(__import__("re").compile(r"[$#] $"), 5), "Cancelled")
    t.equal(t.read("/home/nilka/a.txt"), "1", "скасовано")

    out = sh.sudo("reset -y -k", 40)
    t.hasnt(out, "can't remove")
    t.sessions["nilka"].password = "nilka"
    t.write("/flash/telnet-on", "")  # telnet після скидання вимкнено — як на новому пристрої
    prefs = (t.work / "nilka_prefs.txt").read_text(encoding="utf-8")
    t.has(prefs, "ssid1", "WiFi лишився")
    t.hasnt(prefs, "theme|foo|telnet", "решти налаштувань немає")
    t.equal(t.read("/home/nilka/a.txt"), None)
    t.equal(t.read("/flash/usr/old.txt"), None, "залишки на іншому томі")
    t.equal(t.read("/sd/music/a.txt"), "music")
    t.equal(t.read("/flash/lua/mine.lua"), "print(1)")

    t.stop()
    with open(t.work / "nilka_prefs.txt", "a", encoding="utf-8") as f:
        f.write("telnet\tenabled\t1\n")
    t.start()  # типовий пароль nilka
    t.equal(t.lua('for _, u in ipairs(users.list()) do print(u.name) end').split(), ["root", "nilka", "service"])
    t.see("nilka")
    t.sh.sudo("prefs set wifi ssid1 net")
    out = t.sh.sudo("reset -y", 40)
    t.hasnt((t.work / "nilka_prefs.txt").read_text(encoding="utf-8"), "ssid1", "без -k — і WiFi")
