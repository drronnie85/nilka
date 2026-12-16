# Підтримуване залізо

Одна ОС на кількох платах; застосунки адаптуються під `caps()`, розмір і форму екрана.
Плата обирається при збірці: `pio run -e knob`, `lilka`, `lilka_enc` або `headless`
(`lib/nilka/src/boards/{knob,lilka_v2,lilka_encoder,headless}.h`).

## JC3636K518 Knob (`knob`)

Китайський клон Waveshare ESP32-S3-Knob-Touch-LCD-1.8.

| Вузол | Деталі |
|---|---|
| SoC | ESP32-S3R8: 2×240 МГц, 8 МБ OPI PSRAM, 16 МБ flash |
| Екран | ST77916 QSPI 360×360, круглий (CS14 SCK13 D0..D3 15..18 RST21), підсвітка PWM GPIO47 |
| Тач | CST816, I2C 0x15 (SDA11 SCL12 INT9 RST10) |
| Енкодер | без кнопки, «bidi switch» A8/B7 |
| SD | SDMMC 4-bit: CLK4 CMD3 D0 5 D1 6 D2 42 D3 2 |
| Звук | I2S → PCM5100 (BCK39 WS40 DIN41), перемикач джерела CH445P на GPIO0 |
| Вібро | DRV2605 на I2C тачу (0x5A), LRA, open loop 205 Гц |
| Батарея | GPIO1, дільник 10k/10k; > 4.4 В — живлення від USB |
| Співпроцесор | ESP32 (UART 3 Мбод, TX38/RX48): міст Bluetooth-колонки (`btbridge/`) |
| USB | нативний USB-Serial/JTAG; TinyUSB MSC — SD як флешка |
| Розширення | виведених пінів немає — модуль розширення на ESP32-C3/S3 по ESP-NOW ([протокол](ext-protocol.md)) |

Порт прошивки — USB-C. Навиворіт — CH340 співпроцесора.

## Лілка v2 (`lilka`)

Відкрита українська ігрова консоль: [lilka.dev](https://lilka.dev).

| Вузол | Деталі |
|---|---|
| SoC | ESP32-S3: 8 МБ PSRAM, 16 МБ flash |
| Екран | ST7789 SPI 280×240 (SCK18 MOSI17 MISO8 CS7 DC15), 80 МГц, скруглені кути |
| Кнопки | ↑↓←→ A B C D Select Start: GPIO 38 41 39 40 5 6 10 9 0 4 |
| SD | SDSPI на шині дисплея, CS16 |
| Звук | I2S: BCLK42 LRCK1 DOUT2; баззер — GPIO11 |
| Розширення | P3–P8 = GPIO 48 47 21 14 13 12 (`nilka::ext`, `ext source local`); P6–P8 — ADC2 (АЦП лише без WiFi); UART P4/P3 = RX47/TX48 |
| Батарея | GPIO3, дільник 33k/100k |
| Живлення периферії | GPIO46 = 1 (без нього чорний екран) |

## Лілка v2 з енкодером (`lilka_enc`)

Та сама Лілка v2, але з енкодером замість кнопок і більшим екраном (`LILKA_ENCODER` у Keira). Звуку, баззера й вібро немає.

| Вузол | Деталі |
|---|---|
| Екран | ST7789 SPI 320×240, піни як у Лілки |
| Енкодер | квадратурний: A = GPIO6, B = GPIO5, кнопка = GPIO4 |
| Керування | обертання — вибір; клік — A; утримання 0,5 с — B (назад); натиснути й крутити — ← → |

## Headless (`headless`)

Будь-яка плата без екрана: `NILKA_HAS_DISPLAY` не задано — UI (застосунки, меню, статусбар, шпалери) не збирається,
лишаються оболонка (USB-COM, telnet), мережа, FTP/web, Lua, сервіси, cron, пакети. Решта заліза — як завжди,
через свої `NILKA_HAS_*`. Lua `display`/`image`/`controller` і діалоги `ui.*` дають помилку «no screen on this device»,
`ui.notify`/`ui.alert` пишуть у термінал скрипта.

Готова ціль — голий ESP32-S3 devkit N16R8 (16 МБ flash, 8 МБ OPI PSRAM; PSRAM обов'язкова): `pio run -e headless -t upload`.
SD і роз'єму розширення немає (ext — модуль по ESP-NOW, Lua serial — зі своїми пінами).

## ПК-симулятор

Windows, Win32 GDI. Профілі: `powershell -File sim/run.ps1 [knob|lilka|lilka_enc|both]`.
Миша — тач, колесо — енкодер, стрілки/Z/X/C/V/Backspace/Space — кнопки. Вигадані WiFi-мережі, GPS-UART і
Bluetooth-міст; звук — на колонки ПК.

## Що перевірено

- Knob: дисплей, тач, енкодер, звук у навушниках, консоль через COM.
- Лілка: дисплей, кнопки, SD, USB-флешка.
- Не перевірено на залізі: Bluetooth-колонка, жести Knob, USB-флешка на Knob.
