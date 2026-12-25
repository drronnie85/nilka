"""Чиста система: користувачі, папки, журнал без збоїв."""


def run(t):
    t.has(t.sh.run("uname -a"), r"^nilka ")
    users = t.lua('for _, u in ipairs(users.list()) do print(u.name .. ":" .. u.uid) end')
    t.has(users, r"(?m)^nilka:")
    t.has(users, r"(?m)^service:900$")
    t.hasnt(users, "mira")
    t.hasnt(t.sh.run("ls /home"), "mira")
    t.hasnt(t.sh.run("dmesg"), r"(?i)stack traceback|panic|assert")
