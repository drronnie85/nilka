"""Резервна копія: усе повертається, зайве зникає, пошкоджений архів нічого не чіпає."""
import re

APP = "print('hello app')\n"
INSTALL = 'return { name="bkp", version="1.0", main="bkp.lua", services={{name="bkp", script="bkp.lua", args="--service"}} }'
FILE = "/sd/backup/one.zip"


def run(t):
    sh = t.sh
    t.lua('users.add("bob") users.set_password("bob", "secret1")')
    sh.sudo("pkg install -f " + t.package("bkp", INSTALL, {"bkp.lua": APP}))
    t.write("/home/nilka/notes.txt", "перша")
    t.write("/home/nilka/пробіл і кома, файл.txt", "два")
    t.write("/home/nilka/empty/.keep", "")
    t.write("/home/nilka/cache/CACHEDIR.TAG", "Signature: 8a477f597d28d172789f06886806bc55")
    t.write("/home/nilka/cache/tile", "tile")
    t.write("/sd/music/a.txt", "music")
    sh.sudo("prefs set wifi test1 value1")
    t.write("/home/nilka/x.lua", "print(1)")
    t.equal(sh.run("perm allow /home/nilka/x.lua files"), "")

    t.has(sh.run("backup"), "must be root", "копія лише для root")
    t.has(sh.sudo("backup -n"), r"/home\n")
    out = sh.sudo("backup " + FILE, 60)
    t.has(out, "Done|Готово")
    t.hasnt(out, "not found|skipped|sh:")
    t.hasnt(sh.run("unzip -p " + FILE + " nilka-backup/prefs.lua"), "value1", "архів читає лише root")
    listing = sh.sudo("restore -l " + FILE)
    t.has(listing, "home/nilka/notes.txt")
    t.has(listing, "CACHEDIR.TAG")
    t.hasnt(listing, "cache/tile", "кеш не зберігається")
    t.hasnt(listing, "music")
    t.has(sh.sudo("ls -a /sd/backup"), "one.zip")
    t.hasnt(sh.sudo("ls -a /sd/backup"), r"\.tmp-", "тимчасові файли прибрано")

    # Один файл — без скидання
    t.write("/home/nilka/notes.txt", "друга")
    t.write("/home/nilka/new.txt", "нове")
    t.has(sh.sudo(f"restore -y {FILE} /home/nilka/notes.txt", 30), "Done|Готово")
    t.equal(t.read("/home/nilka/notes.txt"), "перша")
    t.equal(t.read("/home/nilka/new.txt"), "нове", "решта на місці")

    # Пошкоджений архів — відмова до скидання
    good = t.path(FILE).read_bytes()
    bad = bytearray(good)
    for i in range(200, len(bad) // 2, 97):
        bad[i] ^= 0xFF
    t.write("/sd/backup/bad.zip", bytes(bad))
    t.write("/sd/backup/cut.zip", good[: len(good) // 2])
    for name in ("bad", "cut"):
        t.has(sh.sudo(f"restore -y {name}.zip", 30), "damaged|not a nilka backup", name)
        t.equal(t.read("/home/nilka/new.txt"), "нове", "після відмови все на місці")

    # Усе
    sh.sudo("pkg remove bkp")
    t.lua('users.remove("bob")')
    sh.sudo("prefs set wifi test1 other")
    sh.sudo("prefs set junk key 1")
    out = sh.sudo(f"restore -y {FILE}", 90)
    t.hasnt(out, "failed|not restored|can't|not found|too deep", "відновлення")
    t.hasnt(out, "new.txt|Restoring|Відновлюю", "без -v — без журналу")
    t.restart()
    sh = t.sh
    t.equal(t.read("/home/nilka/new.txt"), None, "нового файлу немає")
    t.equal(t.read("/home/nilka/пробіл і кома, файл.txt"), "два")
    t.equal(t.read("/sd/music/a.txt"), "music", "медіа не чіпано")
    t.has(sh.run("pkg list"), "bkp")
    t.has(sh.run("lua /usr/apps/bkp/bkp.lua"), "hello app")
    t.has(sh.run("service"), "bkp")
    t.equal(t.login("bob", "secret1").run("whoami"), "bob", "користувач із паролем")
    t.equal(sh.sudo("prefs get wifi test1"), "value1")
    t.hasnt(sh.sudo("prefs list"), "junk")
    t.has(t.read("/sd/etc/permissions/nilka.conf") or "", "x.lua", "дозволи")
    t.has(sh.run("id service"), "uid=900")

    # -v — журнал кроків
    t.has(sh.sudo("backup -v /sd/backup/two.zip", 60), "notes.txt")
    t.hasnt(sh.sudo("backup /sd/backup/two.zip", 60), "notes.txt")
    out = sh.sudo("restore -y -v /sd/backup/two.zip", 90)
    t.has(out, "Removing: |Видаляю: ")
    t.has(out, "notes.txt")
    t.equal(len(re.findall("reboot to apply|перезапустіть, щоб", out)), 1, "підказка про перезапуск — одна")
    t.hasnt(out, "перезавантажте, щоб")
    t.restart()
    sh = t.sh

    # Ротація: лишаються N найновіших зі стандартним ім'ям, чужі не чіпаються
    for i in range(3):
        sh.sudo("backup -q -k 2", 60)
        import time
        time.sleep(1.1)
    names = [p.name for p in t.path("/sd/backup").glob("nilka-*.zip")]
    t.equal(len(names), 2, "ротація")
    t.check(t.path(FILE).exists(), "архів з іншим ім'ям лишився")
