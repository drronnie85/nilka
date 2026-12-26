"""Фонові команди: wait, $!, код завершення; завершені не тримають пам'ять."""
import re
import time


def run(t):
    sh = t.sh
    t0 = time.time()
    t.has(sh.run("for i in 1 2 3; do sleep 1 & done; wait; echo fin", timeout=20), r"(?m)^fin$")
    t.check(0.9 < time.time() - t0 < 8, "wait чекає, а команди йдуть одночасно")
    t.has(sh.run("false & wait $!; echo code $?"), "code 1")
    t.has(sh.run("true & wait $!; echo code $?"), "code 0")
    t.has(sh.run("wait; echo code $?"), "code 0", "нема кого чекати")
    t.has(sh.run("wait 99999; echo code $?"), "code 127")
    for _ in range(5):
        t.has(sh.run("for i in 1 2 3 4 5 6 7 8; do true & true & true & wait; done; echo fin", timeout=30), r"(?m)^fin$")
    done = re.findall(r"(?m)^\[\d+\] Done", sh.run("jobs"))
    t.check(len(done) <= 16, f"завершених пам'ятаємо небагато: {len(done)}")
