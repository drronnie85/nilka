"""Користувачі з екрана: новий, увійти як, чужий пароль, без sudo — пароль root, автовхід."""
BOARDS = ("knob", "lilka")


def run(t):
    t.lua("screensaver.wake(600)")
    for p in ("Settings", "Device", "Users"):
        t.open(p)
    t.open("Add user")
    t.enter("bob")
    t.enter("secret1")
    t.see("Password changed")
    t.equal(t.login("bob", "secret1").run("whoami"), "bob")

    t.open("Switch user")
    t.open("bob")
    t.enter("wrong")
    t.see("Wrong password")
    t.equal(t.lua("print(users.session())"), "nilka")
    if "Password" not in t.screen():
        t.open("bob")
    t.enter("secret1")
    t.wait(lambda: t.lua("print(users.session())") == "bob", "сеанс bob")
    t.see("bob")
    t.shot("bob")

    # Без sudo: системне — після пароля root
    for p in ("Settings", "Device"):
        t.open(p)
    t.open("^.?.?Name")
    t.see("(?i)password")
    t.back()
    t.hasnt(t.screen(), "(?i)password")
    t.open("Users")
    t.open("Log out")
    t.find("root")
    t.wait(lambda: t.lua("print(users.session())") in ("nil", ""), "сеансу немає")
    t.shot("login")
    t.open("nilka")
    t.enter("nilka")
    t.wait(lambda: t.lua("print(users.session())") == "nilka", "сеанс nilka")

    # Автовхід іншого — після перезапуску
    t.lua('users.set_auto_login("bob")')
    t.restart()
    t.equal(t.lua("print(users.session())"), "bob", "автовхід")
    t.has(t.lua('print(users.remove("bob"))'), "logged in now")
    t.lua('users.set_auto_login("")')
    t.restart()
    t.find("root")
    t.hasnt(t.screen(), "service", "системного у вході немає")
