# ext

The extension module

```
ext [status]
ext on|off|pair|forget|info|shutdown
ext mode PIN in|out|pullup|pulldown|od [V]
ext write PIN V
ext read|adc PIN
ext pwm PIN HZ [DUTY%]
ext watch|stream PIN [MS]
ext events [SEC]
ext blink PIN [N] [MS]
ext i2c SDA SCL [HZ]
ext scan|i2c-end BUS
ext xfer BUS ADDR NREAD [HEX]
ext spi SCK MISO MOSI [HZ] [MODE]
ext spi-xfer BUS CS HEX [NREAD]
ext spi-end BUS
ext uart RX TX BAUD
ext send PORT TEXT
ext recv PORT [SEC]
ext uart-end PORT
ext rx PIN [SEC]
ext tx PIN D1 D2...
```

## The module

- `status` — module, channel, delay, frames
- `on`, `off` — turn on, turn off
- `pair` — pair; on the module, hold BOOT for 2 s
- `forget` — forget the module
- `info` — chip, firmware, pins of the board and the module and what uses them
- `shutdown` — make all pins inputs, close the buses

## Pins

- `mode`, `read`, `write` — mode, read, set the level
- `pwm` — PWM; HZ 0 turns it off
- `adc`, `stream` — voltage once / as a stream of events (0 stops)
- `watch`, `events` — watch a pin (MS is the debounce, 0 stops) / print events
- `blink` — N switches at even intervals, timed by the module itself

## Buses

- `i2c`, `spi`, `uart` — open; prints the number to use afterwards. `-` means no pin
- `scan` — find I2C addresses
- `xfer` — I2C: write HEX, then read NREAD bytes
- `spi-xfer` — SPI: send HEX and receive NREAD more bytes
- `send`, `recv` — UART: send / receive
- `i2c-end`, `spi-end`, `uart-end` — close

## 433 MHz radio

- `rx`, `tx` — capture pulse lengths in µs / replay them

Pin settings are remembered and repeated when the module reconnects.

See also: [gpio](gpio.md), [i2cdetect](i2cdetect.md).
