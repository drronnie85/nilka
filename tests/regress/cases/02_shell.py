"""Оболонка: конвеєри, змінні, архіви."""


def run(t):
    sh = t.sh
    t.equal(sh.run("printf 'b\\na\\nb\\n' | sort | uniq -c | wc -l"), "2")
    t.equal(sh.run("X=5; echo $((X * 2))"), "10")
    t.equal(sh.run("for i in 1 2 3; do echo -n $i; done; echo"), "123")
    sh.run("mkdir -p /tmp/a/b; echo hello > /tmp/a/b/f.txt")
    sh.run("cd /tmp; tar -czf a.tgz a; rm -r a; tar -xzf a.tgz; cd")
    t.equal(sh.run("cat /tmp/a/b/f.txt"), "hello", "tar.gz туди й назад")
    t.has(sh.run("uniq --help; echo $?"), r"usage: uniq \[-cdui\] \[FILE\]\s+0")
    t.equal(sh.run("echo --help"), "--help")
    t.equal(sh.run("cd /tmp; echo hi > z1; gzip z1; ls z1*; gunzip z1.gz; cat z1; ls z1*; rm z1; cd").split(), ["z1.gz", "hi", "z1"], "gzip забирає початковий файл")
    # Lua-команда із сотнями аргументів: виходила за стек Lua й псувала пам'ять
    sh.run("mkdir /tmp/many; cd /tmp/many; for i in $(seq 1 300); do touch f$i; done; cd", timeout=120)
    t.equal(sh.run("cd /tmp/many; md5sum * | grep -c d41d8cd98f00b204e9800998ecf8427e; cd; rm -r /tmp/many", timeout=120), "300")
    # Файл із тисяч коротких рядків: на пристрої забирав усю внутрішню RAM, і система падала
    sh.run("seq 1 30000 | sed 's/$/ some short line/' > /tmp/big.txt", timeout=60)
    t.equal(sh.run("sed -n '/zzz/,$p' /tmp/big.txt; sed -n '29999p' /tmp/big.txt", timeout=60), "29999 some short line")
    t.equal(sh.run("sort -rn /tmp/big.txt | head -n 1; rm /tmp/big.txt", timeout=60), "30000 some short line")
