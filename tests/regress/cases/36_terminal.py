"""Термінал на екрані: журнал, прокручений назад, має той самий вигляд (історія рядків зберігається стиснуто)."""
import time

BOARDS = ("cardputer",)


def frame(t, name):
    """Кадр без статусбару й нижнього рядка з курсором."""
    t.shot(name)
    f = t.work / f"{name}.bmp"
    data = f.read_bytes()
    w, h = (int.from_bytes(data[i:i + 4], "little", signed=True) for i in (18, 22))
    at, bpp = int.from_bytes(data[10:14], "little"), int.from_bytes(data[28:30], "little")
    stride = (w * bpp // 8 + 3) & ~3
    rows = [data[at + stride * y:at + stride * (y + 1)] for y in range(abs(h))]
    if h > 0:
        rows.reverse()
    return b"".join(rows[24:abs(h) - 30])


def run(t):
    t.lua("screensaver.wake(600)")
    colors = "".join(f"\x1b[3{i % 8}m№{i} Привіт, їжак \x1b[7mabc\x1b[0m   x\x1b[1;4m→ end\x1b[0m\n" for i in range(40))
    t.write("/tmp/a.txt", colors)
    t.write("/tmp/b.txt", "".join(f"line {i}\n" for i in range(200)))
    t.write("/tmp/c.txt", "".join(f"more {i}\n" for i in range(30)))
    t.lua('ui.console("cat /tmp/b.txt; cat /tmp/a.txt; sleep 3; cat /tmp/c.txt")')
    time.sleep(2)
    was = frame(t, "before")
    t.check(len(set(was)) > 8, "кадр порожній")
    time.sleep(3)
    t.check(frame(t, "after") != was, "вивід далі не пішов")
    for i in range(60):
        t.sim("kbd 52")  # стрілка вгору — на рядок назад
        time.sleep(0.08)
        if i > 20 and frame(t, "back") == was:
            break
    else:
        t.check(False, "прокручений журнал не збігся")
    t.sim("kbd 28")
    t.see("Apps|Settings")
