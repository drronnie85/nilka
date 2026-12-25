"""Користувачі: чужа домашня закрита, service не змінити, sudo лише в кого є."""


def run(t):
    sh = t.sh
    for cmd in ("userdel service", "usermod -aG sudo service", "useradd service"):
        sh.sudo(cmd)
    t.has(sh.run("id service"), r"uid=900\(service\)", "service на місці")
    t.hasnt(sh.run("id service"), "sudo", "service без sudo")
    t.has(sh.run("ls /var/lib/service"), r"(?i)denied|no such|can't")

    t.lua('users.add("bob") users.set_password("bob", "bob")')
    bob = t.login("bob", "bob")
    t.equal(bob.run("whoami"), "bob")
    bob.run("screenshot /tmp/bob.png")
    t.check(not t.path("/tmp/bob.png").exists(), "чужий екран не зняти")
    sh.run("screenshot /tmp/me.png")
    t.check(t.path("/tmp/me.png").exists(), "свій — можна")
    t.write("/home/nilka/secret.txt", "secret")
    t.hasnt(bob.run("cat /home/nilka/secret.txt"), r"(?m)^secret$")
    bob.run("echo x > /home/nilka/hack.txt")
    t.equal(t.read("/home/nilka/hack.txt"), None, "запис у чужу домашню")
    t.hasnt(bob.sudo("whoami"), r"(?m)^root$")
    t.has(sh.sudo("userdel nilka"), "logged in now")
    sh.sudo("userdel bob")
    t.hasnt(sh.run("cat /etc/passwd"), "bob")
