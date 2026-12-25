"""Мова оболонки й текстові утиліти: ../shell_cases.txt — команди й відповіді справжнього bash."""
import pathlib

CASES = pathlib.Path(__file__).parent.parent / "shell_cases.txt"


def cases():
    cmd, want = None, []
    for line in CASES.read_text(encoding="utf-8").split("\n"):
        if line.startswith("|"):
            want.append(line[1:])
        elif line.startswith("$ ") or not line:
            if cmd is not None:
                text = "".join(w + "\n" for w in want)
                yield cmd, text[:-2] if text.endswith("␄\n") else text  # ␄ — без переносу в кінці
            cmd, want = line[2:] or None, []


def run(t):
    bad = []
    for cmd, want in cases():
        t.write("/tmp/case.sh", cmd + "\n")
        t.sh.run("mkdir -p /tmp/w; cd /tmp/w; sh /tmp/case.sh > /tmp/out.txt 2> /tmp/err.txt")
        got = t.read("/tmp/out.txt") or ""
        if got != want:
            bad.append(f"$ {cmd}\n  треба {want!r}\n  маємо {got!r}\n  {(t.read('/tmp/err.txt') or '').strip()[:200]}")
    t.check(not bad, "розбіжності:\n" + "\n".join(bad))
    # cd, змінні й exit із ( ) та $( ) не виходять назовні і в самому терміналі
    t.equal(t.sh.run("cd /; X=1; (cd /tmp; X=2; exit 3); echo $? $X; pwd"), "3 1\n/")
    t.equal(t.sh.run("V=$(cd /tmp; exit 2); echo $?; pwd"), "2\n/")
