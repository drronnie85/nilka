# Pins

[Command line](README.md) · [What the extension module is](../../extension.md) · [The same from Lua](../../lua/pins.md) · [Українською](../../shell/pins.md)

Names: `P3` is a pin of the board (Lilka), `ext4` or `EXT 4` is a pin of the extension module. For the list, `ext info` or `gpio list`.

## Simple actions

| Command | Description |
|---|---|
| `gpio read PIN`, `gpio write PIN 0\|1`, `gpio mode PIN in\|out\|pullup\|pulldown\|od` | pins of the board (`P3`) and of the extension module (`ext4`); `gpio list` shows them and what uses them |
| `gpio pwm PIN HZ DUTY`, `gpio adc PIN`, `gpio list` | PWM (DUTY 0..1), ADC in mV, pins and what they can do |
| `i2cdetect [-y] SDA SCL [HZ]` | table of I2C addresses on `ext` pins: `i2cdetect P5 P6`, `i2cdetect ext6 ext7` |
| `picocom [-b BAUD] [-e] [-c cr\|lf\|crlf] [--rx PIN --tx PIN] [/dev/ttyS2] [BAUD]` | terminal for the board's UART (the same port as Lua `serial`; the Knob has no pins, use `--rx/--tx`): received data goes to the screen, keys go to the port (`-e` also echoes them, `-c` is what Enter sends, CR by default). Ctrl-A Ctrl-X (or ^C) quits, Ctrl-A Ctrl-A sends Ctrl-A itself |

## ext: everything else

| Command | Description |
|---|---|
| `ext [status]` | state: module, channel, RTT, frames |
| `ext on\|off`, `ext pair`, `ext forget` | the module: enable / pair (hold BOOT on it for 2 s) / forget |
| `ext info` | the module's chip and firmware; pins of the board and the module, what they can do and what uses them |
| `ext mode PIN in\|out\|pullup\|pulldown\|od [V]`, `ext write PIN V`, `ext read PIN` | GPIO |
| `ext pwm PIN HZ [DUTY%]` | PWM (`HZ` 0 turns it off) |
| `ext adc PIN`, `ext stream PIN [MS]` | ADC: once / a stream of events (0 stops it) |
| `ext watch PIN [MS]`, `ext events [SEC]` | watch a pin (debounce, 0 stops it) / print the events |
| `ext blink PIN [N] [MS]` | N toggles timed by the module (even intervals however the frames travel) |
| `ext i2c SDA SCL [HZ]`, `ext scan BUS`, `ext xfer BUS ADDR NREAD [HEX]`, `ext i2c-end BUS` | I2C: open (prints the bus number), scan, transaction (write HEX, then read) |
| `ext spi SCK MISO MOSI [HZ] [MODE]`, `ext spi-xfer BUS CS HEX [NREAD]`, `ext spi-end BUS` | SPI: open (prints the bus number; `-` means no such pin), send HEX and receive NREAD more bytes (prints everything received) |
| `ext uart RX TX BAUD`, `ext send PORT TEXT`, `ext recv PORT [SEC]`, `ext uart-end PORT` | UART: open (prints the port number; `-` means no such pin) |
| `ext rx PIN [SEC]`, `ext tx PIN D1 D2 ...` | OOK 433: capture pulses (prints durations in µs) / replay them (µs) |
| `ext shutdown` | all pins become inputs, buses close |

Pin settings are remembered and repeated when the module reconnects.
