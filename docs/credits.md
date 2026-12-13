# Бібліотеки, натхнення, подяки

## Бібліотеки (входять у прошивку)

| Бібліотека | Для чого | Ліцензія |
|---|---|---|
| [LVGL](https://lvgl.io) 9.3 | інтерфейс | MIT |
| ↳ lodepng, TJpgDec (у складі LVGL) | PNG і JPEG | zlib / BSD-подібна |
| [Lua](https://www.lua.org) 5.4 (`mischief/lua`) | скрипти | MIT |
| [Arduino-ESP32](https://github.com/espressif/arduino-esp32) 3.x / ESP-IDF 5 ([pioarduino](https://github.com/pioarduino)) | ядро, WiFi, NVS, TinyUSB, esp_http_client, mbedTLS | Apache-2.0 / LGPL-2.1 (ядро Arduino) |
| Helix MP3 (в ядрі Arduino-ESP32) | декодер MP3 | RPSL / RCSL (RealNetworks) |
| Шрифти Montserrat (згенеровані `lv_font_conv`) | текст, кирилиця | SIL OFL 1.1 |

Власні реалізації (без чужого коду): MOD- і MIDI-програвачі, мікшер, Lua-сумісність із Keira,
оболонка, telnet/FTP-сервери, HTTP-черга.

## Натхнення

- **[Лілка](https://lilka.dev) і [KeiraOS](https://github.com/and3rson/lilka)** (Андрій «and3rson» Дунай і
  спільнота) — архітектура ОС (app, appmanager, сервіси), Lua API ігор, MadPlayer, сама ідея.
  Звідси взято лише ідеї й імена API; код nilka написано заново.
  Lilka SDK — GPL-2.0, код з неї не копіювався.
- **Гра Asteroids** (пакет `asteroids` у nilka_pkgs) — з KeiraOS, автор and3rson, майже без змін
  (додано керування для Knob). Поширюється на умовах KeiraOS.
- Вендорське демо JC3636K518 і Waveshare ESP32-S3-Knob-Touch-LCD-1.8 — розпіновка, ініціалізація ST77916,
  принцип енкодера.

## Ліцензія

nilka — **GPL-3.0-or-later** (файл [LICENSE](../LICENSE)). Сторонні бібліотеки — на своїх ліцензіях
(таблиця вище).
