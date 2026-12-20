# Піни

[Командний рядок](README.md) · [Що таке модуль розширення](../extension.md) · [Те саме з Lua](../lua/pins.md)

Назви: `P3` — пін плати (Лілка), `ext4` або `EXT 4` — пін модуля розширення, `LED` — світлодіод модуля. Перелік — `ext info` або `gpio list`.

## Прості дії

| Команда | Опис |
|---|---|
| `gpio read PIN`, `gpio write PIN 0\|1`, `gpio mode PIN in\|out\|pullup\|pulldown\|od` | піни плати (`P3`) і модуля розширення (`ext4`, `LED`); `gpio list` — перелік і чим зайняті |
| `gpio pwm PIN HZ DUTY`, `gpio adc PIN`, `gpio list` | ШІМ (DUTY 0..1), АЦП у мВ, піни й можливості |
| `i2cdetect [-y] SDA SCL [HZ]` | таблиця адрес I2C на пінах `ext`: `i2cdetect P5 P6`, `i2cdetect ext6 ext7` |
| `picocom [-b BAUD] [-e] [-c cr\|lf\|crlf] [--rx PIN --tx PIN] [/dev/ttyS2] [BAUD]` | термінал у UART плати (той самий порт, що Lua `serial`; Knob пінів не має — `--rx/--tx`): прийняте — на екран, клавіші — у порт (`-e` — ще й на екран, `-c` — що шле Enter, за замовч. CR). Вихід — Ctrl-A Ctrl-X (або ^C), Ctrl-A Ctrl-A — сам Ctrl-A |

## ext — усе інше

| Команда | Опис |
|---|---|
| `ext [status]` | стан: модуль, канал, RTT, кадри |
| `ext on\|off`, `ext pair`, `ext forget` | модуль: увімкнути / сполучити (на модулі — BOOT 2 с) / забути |
| `ext info` | чип, прошивка модуля; піни плати й модуля, що вміють і чим зайняті |
| `ext mode PIN in\|out\|pullup\|pulldown\|od [V]`, `ext write PIN V`, `ext read PIN` | GPIO |
| `ext pwm PIN HZ [DUTY%]` | ШІМ (`HZ` 0 — вимкнути) |
| `ext adc PIN`, `ext stream PIN [MS]` | АЦП: разово / потік подій (0 — стоп) |
| `ext watch PIN [MS]`, `ext events [SEC]` | стежити за піном (антидребезг, 0 — стоп) / вивести події |
| `ext blink PIN [N] [MS]` | N перемикань за розкладом модуля (рівні проміжки, хоч би як ішли кадри) |
| `ext i2c SDA SCL [HZ]`, `ext scan BUS`, `ext xfer BUS ADDR NREAD [HEX]`, `ext i2c-end BUS` | I2C: відкрити (друкує номер шини), пошук, транзакція (запис HEX, потім читання) |
| `ext spi SCK MISO MOSI [HZ] [MODE]`, `ext spi-xfer BUS CS HEX [NREAD]`, `ext spi-end BUS` | SPI: відкрити (друкує номер шини; `-` — піна немає), передати HEX і прийняти ще NREAD байтів (друкує все прийняте) |
| `ext uart RX TX BAUD`, `ext send PORT TEXT`, `ext recv PORT [SEC]`, `ext uart-end PORT` | UART: відкрити (друкує номер порту; `-` — піна немає) |
| `ext rx PIN [SEC]`, `ext tx PIN D1 D2 ...` | OOK 433: захопити імпульси (друкує тривалості мкс) / відтворити (мкс) |
| `ext shutdown` | усі піни — входи, шини закрити |

Налаштування пінів запам'ятовуються й повторюються, коли модуль перепідключився.
