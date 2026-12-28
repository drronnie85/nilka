#!/usr/bin/env python3
"""exttool — перевірка модуля extbridge з ПК по USB (той самий протокол, що й по ESP-NOW; docs/ext-protocol.md).

    python exttool.py COM7                 інтерактивно (help — команди)
    python exttool.py COM7 info            одна команда
    python exttool.py COM7 "mode 3 out; blink 3 10 100"

Потрібен pyserial (є в penv PlatformIO: %USERPROFILE%/.platformio/penv/Scripts/python.exe).
Текст модуля (журнал) друкується з префіксом "| ".
"""
import random
import shlex
import struct
import sys
import threading
import time

import serial

K_DATA, K_HELLO, K_WELCOME, K_RESET = b"D"[0], b"H"[0], b"W"[0], b"R"[0]
VERSION = 1
MTU = 250

M = dict(IDENTIFY=0x01, CLOCK=0x02, AT=0x03, SHUTDOWN=0x04, PIN_MODE=0x10, PIN_WRITE=0x11, PIN_READ=0x12,
         PIN_WATCH=0x13, PWM=0x18, ADC_READ=0x20, ADC_STREAM=0x21, I2C_SETUP=0x30, I2C_XFER=0x31,
         SPI_SETUP=0x50, SPI_XFER=0x51, SPI_RESULT=0xD1, PULSE_SEND=0x60, PULSE_CAPTURE=0x61, PULSE_STOP=0x62, PULSE_LOAD=0x63, PULSE_REPORT=0xC2, UART_SETUP=0x40, UART_WRITE=0x41, IDENTIFY_R=0x81, CLOCK_R=0x82, PIN_VALUE=0x92, PIN_EVENT=0x93,
         ADC_VALUE=0xA0, ADC_REPORT=0xA1, I2C_RESULT=0xB1, UART_DATA=0xC1, ERROR=0xF0)
NAMES = {v: k for k, v in M.items()}
ERRORS = {1: "bad pin", 2: "bad arg", 3: "busy", 4: "unsupported", 5: "overflow", 6: "late", 7: "not setup"}
MODES = {"in": 0, "out": 1, "pullup": 2, "pulldown": 3, "od": 4}


def crc16(d):
    c = 0xFFFF
    for b in d:
        c ^= b << 8
        for _ in range(8):
            c = ((c << 1) ^ 0x1021) & 0xFFFF if c & 0x8000 else (c << 1) & 0xFFFF
    return c


class Module:
    WINDOW = 8
    RTO = 0.08

    def __init__(self, port):
        # DTR/RTS не чіпати: на USB-JTAG C3/S3 їхня зміна скидає чип (і може лишити його в завантажувачі)
        self.ser = serial.Serial()
        self.ser.port, self.ser.baudrate, self.ser.timeout = port, 115200, 0.01
        self.ser.dtr = self.ser.rts = False
        self.ser.open()
        self.lock = threading.RLock()
        self.session = random.randint(1, 255)
        self.tx_seq = 0
        self.rx_expect = 0
        self.unacked = []  # [(seq, frame)]
        self.outbox = []  # [(id, body)]
        self.rtx_at = 0
        self.welcome = threading.Event()
        self.waiters = {}  # (id, tag) -> [Event, payload]
        self.tag = 0
        self.offset_us = None
        self.text = b""
        threading.Thread(target=self._reader, daemon=True).start()
        threading.Thread(target=self._ticker, daemon=True).start()

    # --- кадри
    def _write(self, frame):
        c = crc16(frame)
        self.ser.write(bytes([0xA5, 0x5A, len(frame) & 255, len(frame) >> 8]) + frame + bytes([c & 255, c >> 8]))

    def _reader(self):
        st, ln, buf = 0, 0, b""
        while True:
            data = self.ser.read(256)
            for b in data:
                if st == 0:
                    if b == 0xA5:
                        st = 1
                    else:
                        self._text(b)
                elif st == 1:
                    st = 2 if b == 0x5A else (1 if b == 0xA5 else 0)
                elif st == 2:
                    ln, st = b, 3
                elif st == 3:
                    ln |= b << 8
                    buf = b""
                    st = 4 if 0 < ln <= MTU else 0
                elif st == 4:
                    buf += bytes([b])
                    if len(buf) == ln:
                        st, crc = 5, 0
                elif st == 5:
                    crc, st = b, 6
                else:
                    st = 0
                    if (crc | b << 8) == crc16(buf):
                        self._frame(buf)

    def _text(self, b):
        if b in (10, 13):
            if self.text:
                print("| " + self.text.decode("utf-8", "replace"))
                self.text = b""
        else:
            self.text += bytes([b])

    def _frame(self, f):
        with self.lock:
            if f[0] == K_WELCOME and len(f) >= 3 and f[2] == self.session:
                if f[1] != VERSION:
                    print(f"! версія модуля {f[1]}, наша {VERSION}")
                self.welcome.set()
            elif f[0] == K_RESET:
                print("! модуль: невідомий сеанс — перепідключаюсь")
                threading.Thread(target=self.connect, daemon=True).start()
            elif f[0] == K_DATA and len(f) >= 4 and f[1] == self.session:
                acked = (f[3] - (self.tx_seq - len(self.unacked))) & 255
                if 0 < acked <= len(self.unacked):
                    del self.unacked[:acked]
                    self.rtx_at = time.monotonic()
                if len(f) == 4:
                    return
                if f[2] == self.rx_expect:
                    self.rx_expect = (self.rx_expect + 1) & 255
                    i = 4
                    while i + 2 <= len(f):
                        mid, ln = f[i], f[i + 1]
                        self._message(mid, f[i + 2:i + 2 + ln])
                        i += 2 + ln
                self._write(bytes([K_DATA, self.session, self.tx_seq, self.rx_expect]))  # ack

    def _ticker(self):
        while True:
            time.sleep(0.002)
            with self.lock:
                if not self.welcome.is_set():
                    continue
                while self.outbox and len(self.unacked) < self.WINDOW:
                    body = b""
                    while self.outbox and 4 + len(body) + 2 + len(self.outbox[0][1]) <= MTU:
                        mid, b = self.outbox.pop(0)
                        body += bytes([mid, len(b)]) + b
                    f = bytes([K_DATA, self.session, self.tx_seq, 0]) + body
                    if not self.unacked:
                        self.rtx_at = time.monotonic()
                    self.unacked.append(f)
                    self.tx_seq = (self.tx_seq + 1) & 255
                    self._write(f[:3] + bytes([self.rx_expect]) + f[4:])
                if self.unacked and time.monotonic() - self.rtx_at > self.RTO:
                    for f in self.unacked:
                        self._write(f[:3] + bytes([self.rx_expect]) + f[4:])
                    self.rtx_at = time.monotonic()

    def connect(self):
        with self.lock:
            self.welcome.clear()
            self.session = self.session % 255 + 1
            self.tx_seq = self.rx_expect = 0
            self.unacked, self.outbox = [], []
        for _ in range(20):
            self._write(bytes([K_HELLO, VERSION, self.session]))
            if self.welcome.wait(0.2):
                return True
        raise SystemExit("модуль не відповідає (H)")

    # --- повідомлення
    def send(self, name, body=b""):
        with self.lock:
            self.outbox.append((M[name], body))

    def request(self, name, pre, post, reply, timeout=1.0):
        """Тіло = pre + тег + post; чекає відповідь reply з тим самим тегом."""
        with self.lock:
            self.tag = (self.tag + 1) & 255
            tag = self.tag
            ev = [threading.Event(), None, M[name]]
            self.waiters[(M[reply], tag)] = ev
            self.outbox.append((M[name], pre + bytes([tag]) + post))
        if not ev[0].wait(timeout):
            self.waiters.pop((M[reply], tag), None)
            raise TimeoutError(f"немає відповіді на {name}")
        if ev[1] is None:
            raise RuntimeError(f"{name} не виконано")
        return ev[1]

    def _message(self, mid, b):
        name = NAMES.get(mid, hex(mid))
        if mid in (M["CLOCK_R"], M["PIN_VALUE"], M["ADC_VALUE"], M["I2C_RESULT"], M["SPI_RESULT"]) and b:
            ev = self.waiters.pop((mid, b[0]), None)
            if ev:
                ev[1] = b[1:]
                ev[0].set()
                return
        if mid == M["IDENTIFY_R"]:
            ev = self.waiters.pop((mid, 0), None)
            if ev:
                ev[1] = b
                ev[0].set()
                return
        if mid == M["ERROR"]:
            print(f"! помилка {NAMES.get(b[0], hex(b[0]))}: {ERRORS.get(b[1], b[1])} ({b[2]})")
            for key, ev in list(self.waiters.items()):  # запит, на який прийшла помилка, не чекає тайм-ауту
                if ev[2] == b[0]:
                    self.waiters.pop(key, None)
                    ev[0].set()
        elif mid == M["PIN_EVENT"]:
            pin, v, clk = struct.unpack("<BBI", b)
            print(f"~ pin {pin} = {v}  @{clk}")
        elif mid == M["ADC_REPORT"]:
            pin, clk, mv = struct.unpack("<BIH", b)
            print(f"~ adc {pin} = {mv} mV  @{clk}")
        elif mid == M["PULSE_REPORT"]:
            pin, off, total, first = struct.unpack("<BHHB", b[:6])
            durs = struct.unpack("<%dH" % ((len(b) - 6) // 2), b[6:])
            print(f"~ імпульси pin {pin} off {off}/{total} first {first}: {' '.join(map(str, durs))}")
        elif mid == M["UART_DATA"]:
            print(f"~ uart{b[0]}: {b[1:]!r}")
        else:
            print(f"? {name} {b.hex()}")

    def identify(self):
        text, off = b"", 0
        while True:
            with self.lock:
                ev = [threading.Event(), None]
                self.waiters[(M["IDENTIFY_R"], 0)] = ev
                self.outbox.append((M["IDENTIFY"], struct.pack("<H", off)))
            if not ev[0].wait(1):
                raise TimeoutError("IDENTIFY")
            o, total = struct.unpack("<HH", ev[1][:4])
            text += ev[1][4:]
            off = len(text)
            if off >= total or len(ev[1]) <= 4:
                return text.decode()

    def sync_clock(self, n=5):
        best = None
        for _ in range(n):
            t0 = time.perf_counter()
            r = self.request("CLOCK", b"", b"", "CLOCK_R")
            t1 = time.perf_counter()
            mcu = struct.unpack("<Q", r)[0]
            rtt = t1 - t0
            if best is None or rtt < best[0]:
                best = (rtt, mcu - (t0 + t1) / 2 * 1e6)
        self.offset_us = best[1]
        return best[0]

    def mcu_clock(self, at_host_s):
        return int(at_host_s * 1e6 + self.offset_us) & 0xFFFFFFFF


def run(m, line):
    a = shlex.split(line)
    if not a:
        return
    c, a = a[0], a[1:]
    n = lambda i, d=None: int(a[i], 0) if len(a) > i else d
    if c == "help":
        print(__doc__ + """
команди:
  info                       словник модуля
  clock                      синхронізація годинника (RTT)
  mode PIN in|out|pullup|pulldown|od [V]
  write PIN V / read PIN
  watch PIN [DEBOUNCE_MS]    події зміни (0 — вимкнути)
  pwm PIN FREQ DUTY%         (FREQ 0 — вимкнути)
  adc PIN / stream PIN MS    (MS 0 — стоп)
  i2c BUS SDA SCL [FREQ]     налаштувати шину (FREQ 0 — закрити)
  scan [BUS]                 пошук пристроїв I2C
  xfer BUS ADDR NREAD [HEX]  транзакція I2C (запис HEX, потім читання NREAD)
  spi BUS SCK MISO MOSI [FREQ] [MODE]   шина SPI (FREQ 0 — закрити; пін 255 — немає)
  spix BUS CS HEX [NREAD]    обмін SPI під CS: передати HEX, прийняти ще NREAD
  uart PORT RX TX BAUD       (піни 255 — немає; BAUD 0 — закрити)
  send PORT TEXT             у UART (+\\r\\n)
  rx PIN [GAP] [MIN] [TMO] [MAX]   захопити OOK (мкс); друк у M_PULSE_REPORT
  tx PIN D1 D2 ...           відтворити імпульси (мкс, перший рівень високий)
  blink PIN N MS             N перемикань за розкладом (M_AT) — перевірка точних міток часу
  shutdown / sleep S / quit""")
    elif c == "info":
        print(m.identify(), end="")
    elif c == "clock":
        rtt = m.sync_clock(10)
        print(f"RTT {rtt * 1000:.2f} мс, зсув {m.offset_us / 1e6:.3f} с")
    elif c == "mode":
        m.send("PIN_MODE", bytes([n(0), MODES[a[1]], n(2, 0)]))
    elif c == "write":
        m.send("PIN_WRITE", bytes([n(0), n(1)]))
    elif c == "read":
        r = m.request("PIN_READ", bytes([n(0)]), b"", "PIN_VALUE")
        print(f"pin {r[0]} = {r[1]}")
    elif c == "watch":
        m.send("PIN_WATCH", bytes([n(0), n(1, 10)]))
    elif c == "pwm":
        duty = int(float(a[2]) / 100 * 65535) if len(a) > 2 else 32768
        m.send("PWM", struct.pack("<BIH", n(0), n(1), min(duty, 65535)))
    elif c == "adc":
        r = m.request("ADC_READ", bytes([n(0)]), b"", "ADC_VALUE")
        print(f"adc {r[0]} = {struct.unpack('<H', r[1:3])[0]} mV")
    elif c == "stream":
        m.send("ADC_STREAM", struct.pack("<BH", n(0), n(1)))
    elif c == "i2c":
        m.send("I2C_SETUP", struct.pack("<BBBI", n(0), n(1), n(2), n(3, 100000)))
    elif c == "scan":
        bus, found = n(0, 0), []
        for addr in range(0x08, 0x78):
            r = m.request("I2C_XFER", bytes([bus]), bytes([addr, 0]), "I2C_RESULT")
            if r[0] == 6:
                print("шина не налаштована: i2c BUS SDA SCL")
                return
            if r[0] == 0:
                found.append(f"0x{addr:02X}")
        print("знайдено:", " ".join(found) or "нічого")
    elif c == "xfer":
        data = bytes.fromhex(a[3]) if len(a) > 3 else b""
        r = m.request("I2C_XFER", bytes([n(0)]), bytes([n(1), n(2)]) + data, "I2C_RESULT")
        print(f"status {r[0]}, read {r[1:].hex(' ')}")
    elif c == "spi":
        m.send("SPI_SETUP", struct.pack("<BBBBIB", n(0), n(1), n(2), n(3), n(4, 4000000), n(5, 0)))
    elif c == "spix":
        data = bytes.fromhex(a[2]) + bytes(n(3, 0))
        r = m.request("SPI_XFER", bytes([n(0)]), bytes([1, n(1), 3, len(data)]) + data + b"\x02", "SPI_RESULT")
        print(f"status {r[0]}, read {r[1:].hex(' ')}")
    elif c == "rx":
        m.send("PULSE_CAPTURE", struct.pack("<BHHHH", n(0), n(1, 5000), n(2, 60), n(3, 5000), n(4, 512)))
    elif c == "tx":
        durs = [int(x, 0) for x in a[1:]]
        for i in range(0, len(durs), 100):
            m.send("PULSE_LOAD", struct.pack("<H", i) + b"".join(struct.pack("<H", d) for d in durs[i:i + 100]))
        m.send("PULSE_SEND", struct.pack("<BBHHIIB", n(0), 1, len(durs), 1, 0, 0, 33))
    elif c == "uart":
        m.send("UART_SETUP", struct.pack("<BBBIB", n(0), n(1), n(2), n(3), 3))
    elif c == "send":
        m.send("UART_WRITE", bytes([n(0)]) + (" ".join(a[1:]) + "\r\n").encode())
    elif c == "blink":
        pin, cnt, ms = n(0), n(1, 10), n(2, 100)
        if m.offset_us is None:
            m.sync_clock()
        start = time.perf_counter() + 0.1
        for i in range(cnt):
            m.send("AT", struct.pack("<I", m.mcu_clock(start + i * ms / 1000)))
            m.send("PIN_WRITE", bytes([pin, (i + 1) % 2]))
        print(f"заплановано {cnt} перемикань по {ms} мс")
    elif c == "shutdown":
        m.send("SHUTDOWN")
    elif c == "sleep":
        time.sleep(float(a[0]))
    elif c in ("quit", "exit"):
        raise SystemExit
    else:
        print("? help")


def main():
    for f in (sys.stdout, sys.stderr):
        try:
            f.reconfigure(encoding='utf-8', errors='replace')
        except Exception:
            pass
    if len(sys.argv) < 2:
        print(__doc__)
        return
    m = Module(sys.argv[1])
    m.connect()
    print("сеанс", m.session)
    cmds = " ".join(sys.argv[2:])
    if cmds:
        for part in cmds.split(";"):
            try:
                run(m, part)
            except (TimeoutError, RuntimeError, ValueError, IndexError, KeyError) as e:
                print("!", e)
        time.sleep(0.3)
        return
    while True:
        try:
            line = input("ext> ")
        except EOFError:
            break
        try:
            run(m, line)
        except (TimeoutError, RuntimeError, ValueError, IndexError, KeyError) as e:
            print("!", e)


if __name__ == "__main__":
    main()
