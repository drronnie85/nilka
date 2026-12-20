#!/usr/bin/env python3
"""Пасивно читати USB-порт N секунд — консоль модуля розширення або лог пристрою.

    python tools/devtest/serial_read.py COM14 5            # читати 5 с
    python tools/devtest/serial_read.py COM14 5 --send pair # спершу надіслати рядок, тоді читати

DTR/RTS опущені (щоб не скинути ESP32-C3). Потрібен pyserial.
"""
import argparse
import sys
import time

import serial  # pyserial


def main():
    ap = argparse.ArgumentParser(description="Passive serial reader for nilka modules")
    ap.add_argument("port")
    ap.add_argument("seconds", type=float)
    ap.add_argument("--send", help="line to send before reading (module console command)")
    ap.add_argument("--baud", type=int, default=115200)
    args = ap.parse_args()

    sys.stdout.reconfigure(encoding="utf-8")
    ser = serial.Serial()
    ser.port, ser.baudrate, ser.timeout = args.port, args.baud, 0.2
    ser.dtr = ser.rts = False
    ser.open()
    time.sleep(0.3)
    if args.send:
        ser.write((args.send + "\r\n").encode("utf-8"))
    out, end = b"", time.time() + args.seconds
    while time.time() < end:
        out += ser.read(4096)
    ser.close()
    print(out.decode("utf-8", "replace"))


if __name__ == "__main__":
    main()
