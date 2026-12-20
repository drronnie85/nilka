#!/usr/bin/env python3
"""Прогнати команди через USB-консоль пристрою nilka (serialconsole, вхід root без пароля).

    python tools/devtest/console.py COM5 -c "free" -c "ps"       # кілька команд
    python tools/devtest/console.py COM5 -f cmds.txt             # рядки з файлу
    echo "dmesg | tail" | python tools/devtest/console.py COM5   # зі stdin
    python tools/devtest/console.py COM5 --wait 8 -c "lua x.lua" # чекати 8 с на вивід кожної

DTR/RTS тримаємо опущеними: зміна DTR/RTS скидає ESP32-C3 (модуль розширення) і може лишити його
в завантажувачі. ANSI-коди з виводу прибираємо. Для роботи потрібен pyserial (`pip install pyserial`).
"""
import argparse
import re
import sys
import time

import serial  # pyserial

ANSI = re.compile(r"\x1b\[[0-9;?]*[A-Za-z]")


def read(ser, seconds):
    out, end = b"", time.time() + seconds
    while time.time() < end:
        out += ser.read(4096)
    return ANSI.sub("", out.decode("utf-8", "replace")).replace("\r", "")


def main():
    ap = argparse.ArgumentParser(description="USB root console runner for nilka devices")
    ap.add_argument("port", help="serial port, e.g. COM5 or /dev/ttyACM0")
    ap.add_argument("-c", "--cmd", action="append", default=[], help="command to run (repeatable)")
    ap.add_argument("-f", "--file", help="file with one command per line")
    ap.add_argument("--wait", type=float, default=1.5, help="seconds to collect output after each command")
    ap.add_argument("--baud", type=int, default=115200)
    args = ap.parse_args()

    cmds = list(args.cmd)
    if args.file:
        cmds += [l for l in open(args.file, encoding="utf-8").read().splitlines() if l.strip()]
    if not cmds and not sys.stdin.isatty():
        cmds += [l for l in sys.stdin.read().splitlines() if l.strip()]
    if not cmds:
        ap.error("no commands (use -c, -f or stdin)")

    sys.stdout.reconfigure(encoding="utf-8")
    ser = serial.Serial()
    ser.port, ser.baudrate, ser.timeout = args.port, args.baud, 0.2
    ser.dtr = ser.rts = False
    ser.write_timeout = 3
    ser.open()
    time.sleep(1)
    ser.write(b"\r\n")
    read(ser, 1.5)  # промпт
    for c in cmds:
        ser.write(c.encode("utf-8") + b"\r\n")
        print(read(ser, args.wait))
    ser.close()


if __name__ == "__main__":
    main()
