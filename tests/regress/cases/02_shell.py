"""Оболонка: конвеєри, змінні, архіви, довідка."""


def run(t):
    sh = t.sh
    t.equal(sh.run("printf 'b\\na\\nb\\n' | sort | uniq -c | wc -l"), "2")
    t.equal(sh.run("X=5; echo $((X * 2))"), "10")
    t.equal(sh.run("for i in 1 2 3; do echo -n $i; done; echo"), "123")
    sh.run("mkdir -p /tmp/a/b; echo hello > /tmp/a/b/f.txt")
    sh.run("cd /tmp; tar -czf a.tgz a; rm -r a; tar -xzf a.tgz; cd")
    t.equal(sh.run("cat /tmp/a/b/f.txt"), "hello", "tar.gz туди й назад")
    t.has(sh.run("man pkg | head -n 20"), "pkg")
