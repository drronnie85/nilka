# ext

Модуль розширення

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

## Модуль

- `status` — модуль, канал, затримка, кадри
- `on`, `off` — увімкнути, вимкнути
- `pair` — сполучити; на модулі — тримати BOOT 2 с
- `forget` — забути модуль
- `info` — чип, прошивка, піни плати й модуля та чим вони зайняті
- `shutdown` — усі піни — входи, шини закрити

## Піни

- `mode`, `read`, `write` — режим, прочитати, поставити рівень
- `pwm` — ШІМ; HZ 0 — вимкнути
- `adc`, `stream` — напруга разово / потоком подій (0 — стоп)
- `watch`, `events` — стежити за піном (MS — від брязкоту, 0 — стоп) / друкувати події
- `blink` — N перемикань з рівними проміжками, їх відмірює сам модуль

## Шини

- `i2c`, `spi`, `uart` — відкрити; друкує номер, який передавати далі. `-` — піна немає
- `scan` — знайти адреси I2C
- `xfer` — I2C: записати HEX, потім прочитати NREAD байтів
- `spi-xfer` — SPI: передати HEX і прийняти ще NREAD байтів
- `send`, `recv` — UART: надіслати / прийняти
- `i2c-end`, `spi-end`, `uart-end` — закрити

## Радіо 433 МГц

- `rx`, `tx` — записати тривалості імпульсів у мкс / відтворити їх

Налаштування пінів запам'ятовуються й повторюються, коли модуль перепідключився.

Див. також: [gpio](gpio.md), [i2cdetect](i2cdetect.md).
