# Бібліотеки, натхнення, подяки

## Бібліотеки (входять у прошивку)

| Бібліотека | Для чого | Ліцензія |
|---|---|---|
| [LVGL](https://lvgl.io) 9.3 | інтерфейс | MIT |
| ↳ lodepng, TJpgDec (у складі LVGL) | PNG і JPEG | zlib / BSD-подібна |
| [Lua](https://www.lua.org) 5.4 (`mischief/lua`) | скрипти | MIT |
| [Arduino-ESP32](https://github.com/espressif/arduino-esp32) 4.x / ESP-IDF 6 ([pioarduino](https://github.com/pioarduino)) | ядро, WiFi, NVS, TinyUSB, esp_http_client, mbedTLS | Apache-2.0 / LGPL-2.1 (ядро Arduino) |
| Helix MP3 (в ядрі Arduino-ESP32) | декодер MP3 | RPSL / RCSL (RealNetworks) |
| [TweetNaCl](https://tweetnacl.cr.yp.to) (арифметика Ed25519/X25519 у `lib/nilka/src/ed25519.cpp`) | SSH | Public Domain |
| Шрифти X11 misc-fixed (7x13, 10x20, 6x13) зі складу U8g2 — тема Lilka (пакет) | піксельний шрифт Лілки | public domain |
| Шрифти X11 misc-fixed (6x12, 8x13, 10x20) зі складу U8g2 | застосунок «Термінал» | public domain |
| Шрифти Montserrat (згенеровані `lv_font_conv`) | текст, кирилиця | SIL OFL 1.1 |

Власні реалізації (без чужого коду): MOD- і MIDI-програвачі, мікшер, Lua-сумісність із Keira,
оболонка, SSH/telnet/FTP-сервери, HTTP-черга.

## Натхнення

- **[Лілка](https://lilka.dev) і [KeiraOS](https://github.com/and3rson/lilka)** (Андрій «and3rson» Дунай і
  спільнота) — архітектура ОС (app, appmanager, сервіси), Lua API ігор, MadPlayer, сама ідея.
  Звідси взято лише ідеї й імена API; код nilka написано заново.
  Lilka SDK — GPL-2.0, код з неї не копіювався.
- **Гра Asteroids** (пакет `asteroids` у nilka_pkgs) — з KeiraOS, автор and3rson, майже без змін
  (додано керування для Knob). Поширюється на умовах KeiraOS.
- Вендорське демо JC3636K518 і Waveshare ESP32-S3-Knob-Touch-LCD-1.8 — розпіновка, ініціалізація ST77916,
  принцип енкодера.

## Музика, картинки й відео (`sdcard/media`)

Лише Public Domain і CC0 (подробиці й посилання — `sdcard/media/LICENSES.txt`):
- MIDI — [Mutopia Project](https://www.mutopiaproject.org): Joplin, Mozart, Grieg, Bach (Public Domain);
- MOD — [The Mod Archive](https://modarchive.org) через [Big MOD Music Pack](https://computermouth.itch.io/big-mod-music-pack): Drozerix, Musix (Public Domain);
- WAV/MP3 — Juhani Junkala, [Chiptune Adventures](https://opengameart.org/content/4-chiptunes-adventure) (CC0);
- MP3 — Scott Joplin, Maple Leaf Rag, piano roll 1916 ([Wikimedia Commons](https://commons.wikimedia.org/wiki/File:Maple_Leaf_Rag_-_played_by_Scott_Joplin_1916_sample.ogg), Public Domain);
- картинки (планети: JPG, PNG, BMP, GIF) і відео MJPEG — власні, згенеровані `tools/gen_sample_planets.py` і
  `tools/gen_sample_video.py` (CC0);
- заставка завантаження `data/boot.gif` — теж власна, `tools/gen_boot.py` (CC0).

## Ліцензія

nilka — **GPL-3.0-or-later** (файл [LICENSE](../LICENSE)). Сторонні бібліотеки — на своїх ліцензіях
(таблиця вище).
