# Звук: аудіо, баззер, вібро, BT-аудіо, формати

> Витяг з `CLAUDE.md` -> «Архітектура». Карта всіх тем — [README](README.md). Перехресні
> посилання «вище/нижче» можуть вести в інший файл теми.

- Звук (`NILKA_HAS_AUDIO/BUZZER/VIBRO` у boards/*.h, `#ifndef` — можна вимкнути -D...=0; програми питають `available()`):
  `nilka::audio` (`audio.cpp` — мікшер 8 голосів 44100 стерео: звуки WAV PCM 8/16 у PSRAM з лінійною інтерполяцією, тони
  square/sine/triangle/saw/noise, обвідна проти клацань; таск "audio" core 0 prio 5; тиша > 1 с — вихід вимикається;
  бекенд `audio_backend.h`: `audio_esp.cpp` I2S std / `sim/sim_audio.cpp` waveOut, winmm). Knob: PCM5100, BCK39 WS40 DIN41,
  перемикач джерела CH445P на GPIO0 (`NILKA_AUDIO_SEL_LEVEL` = 1 — S3, перевірено; навушники грають), XSMT ЦАП — на
  співпроцесорі (IO32). Лілка: BCLK42 LRCK1 DOUT2. `nilka::buzzer` — мелодії як Keira ((60000/tempo)/|size|, <0 — x1.5), вихід LEDC
  (Лілка GPIO11) або емуляція квадратом через audio (Knob, sim). `nilka::vibro` — DRV2605 (0x5A, на I2C тачу, LRA, бібліотека 6;
  play(effect), pulse(ms, сила) через RTP + esp_timer; автокалібрування на Knob не проходить ні як LRA, ні як ERM
  (0xe8/0xec) -> LRA open loop на `NILKA_VIBRO_LRA_HZ` = 205 (підібрано на дотик через `vibro._reg`));
  sim — лог. Lua (`lua/sound.cpp`): audio/buzzer/vibro з `.available`,
  `notes.*`, `sys.has()`; кінець скрипта — `stopSound()`. Keira: resources.load_audio -> WAV, audio.set_volume/... .
  `ui.menu(title, items, fn)` — меню не закривається, fn(i) на вибір (true — закрити). 
  `system/feedback.*` — prefs "sound" (vol, vibro) і віброклац на Rotate/Tap/A; Settings -> Sound.
  BT-аудіо — колонка чи навушники (`nilka::btaudio`, `NILKA_HAS_BTAUDIO`): S3 має лише BLE, тож через співпроцесор ESP32 з прошивкою
  `btbridge/` (окремий PlatformIO-проєкт: `pio run -d btbridge -t upload --upload-port COMx`; USB-C навиворіт —
  CH340 на співпроцесор). Заводська прошивка співпроцесора (`TAIJI_KNOB_32`, IDF 5.4) — A2DP *sink* + AVRCP (трек/
  обкладинка по UART) + BLE HID, колонку не вміє. btbridge: A2DP source через legacy PCM-колбек
  (`esp_a2dp_legacy_api.h`; новий API IDF 6 хоче закодований SBC), XSMT IO32 = 1, пошук лише COD audio, PIN 0000/SSP,
  адреса в NVS, автопідключення 8 с. Канал UART 3 Мбод (S3 TX38/RX48 <-> ESP32 IO18/IO23), кадри `A5 5A тип len16 дані сума`:
  'C' команда (scan/connect/disconnect/forget/tone/status), 'P' PCM, 'E' подія, 'G' кредит; міст тримає наперед ~6 КБ (~35 мс; решта затримки — SBC і буфер колонки). disconnect вимикає автопідключення (NVS "auto")
  і відхиляє вхідні від колонки до наступного connect. UART до мосту: TX 4 КБ, RX 1 КБ.
  Поки Streaming — мікшер audio шле на колонку (I2S вимкнено, темп — кредити), тишу не шле. Без btbridge `available()` false; `supported()` — плата з мостом
  (пункт Bluetooth у налаштуваннях і швидкій панелі є завжди, сторінка каже «Немає BT-моста»).
  sim: вигаданий міст (`sim/sim_btaudio.cpp`), PCM грає на колонки ПК. UI: Параметри -> Зв'язок -> Bluetooth -> Аудіо, швидка панель
  (`rom/apps/bluetooth`, Lua `btaudio.*`; connect/disconnect/forget/set_enabled — root). Вимкнений (`btaudio::setEnabled`) або міст мовчить 30 с —
  таск btlink і UART закрито, внутрішню RAM звільнено. На залізі НЕ перевірено.
- Звукові формати й потоки (`audio.h`): `Stream` (rate, read стерео, rewind, duration; назви з метаданих немає — MadPlayer показує ім'я файлу), `openStream(path)` за розширенням:
  WAV (`audio.cpp`), MP3 — ESP: Helix (`audio_mp3_esp.cpp`, бібліотека вже в Arduino-ядрі), sim: Media Foundation
  (`sim/sim_mp3.cpp`; лінк mfplat mfreadwrite mfuuid ole32); MOD — власний програвач (`audio_mod.cpp`, ProTracker 4..32 кан.,
  основні ефекти, кінець — повтор позиції); MIDI — власний SMF 0/1 + синтезатор (`audio_midi.cpp`, тембри за групами GM, ударні,
  24 голоси). Тривалість MOD/MIDI — сухим прогоном. `playStream/playFile`: таск "audio feed" (core 0 prio 4, стек 12 КБ)
  декодує в кільце 16384 кадрів (PSRAM), мікшер читає з інтерполяцією; декодер видаляється у feed-таску. `setPaused`, `position`,
  `duration`, `setVoiceVolume`, `scope()` (осцилограф). `audio::load` — будь-який формат цілком (до 20 с). AAC/FLAC — немає.
  Lua: `audio.load` (усі формати), `audio.stream(path, opts)`, `audio.pause(v [, bool])`, `audio.position/duration(v)`.
- `apps/madplayer` — MadPlayer: музика, зображення, відео — один застосунок (fullscreen), гортає всі медіафайли папки підряд
  (`MadPlayerApp::openFile/kindOf`; Files відкриває все ним). Вид — `MediaView` (mediaview.h: open/busy/activate/tick/showVolume/ended/
  keepAwake) у власному контейнері, міняється за родом файлу: audioview (трек відкриває таск; осцилограф, дуга/смуга прогресу),
  imageview (декодування в таску зі зменшенням під екран, GIF — lv_gif; назва й розмір — на місці назви й часу музики, тап — сховати), videoview (MJPEG,
  таск "video"). Керування однакове для всіх родів: ←→/свайп — файл, енкодер/↑↓ — гучність (`showVolume`);
  швидке гортання проміжних не відкриває (`pending`); кінець треку — наступний ТРЕК (обкладинки пропускає).
  Демо-файли (згенеровані) — `data/media/`. Скрипт симу: `key N` — номер nilka::Key (Up 0, Down 1, Left 2, Right 3, A 4, B 5).
- GIF — `LV_USE_GIF`, lv_gif у MadPlayer (файл цілком у PSRAM, масштаб під екран). MJPEG — MadPlayer (videoview.cpp): таск "video"
  (core 1, як "lua push") шукає SOI/EOI, `ui::JpegFrameDecoder` (`system/jpegframe.*`: ESP — esp_new_jpeg з ядра, RGB565_BE;
  sim — TJpgDec), два буфери + `ui::pushFrame`, ~30 к/с, по колу; тап — пауза.
- Системні звуки (`system/sounds.*`): події notify error charge discharge battery_low screenshot connect disconnect; звук —
  особисте "sounds"/<подія> ("" тема, off, шлях, RTTTL) -> theme.lua `sounds` (`theme::sound`) -> вбудований RTTTL; вихід
  "sounds"/output auto|speaker|buzzer|off; раз на 2 с на подію, тиша під час `audio::streaming()`. Таск "sounds" (6 КБ PSRAM; play() лише ставить біт події — network-таск має 4 КБ, переповнювався)
  раз на секунду стежить за USB/рівнем батареї/BT/модулем. `ui::notify(text, ms, NotifyKind::Info|Error|Silent)`; знімок —
  свій звук + Silent. `nilka::rtttl` (lib): parse + `Player` (динамік — тони мікшера, баззер — playMelody з tempo 0 = мс);
  системний Player позначає голоси `audio::markSystem` — `stopAll` (кінець скрипта) їх не обриває. Lua `rtttl.*`, `sounds.*`
  (lua/sound.cpp), UI — Settings -> Звук -> Системні звуки (rom/apps/sound).
  Тач: `touchLatched` у ui.cpp — TouchDown віддається LVGL хоч раз (LVGL під Lua-шпалерами рендерить ~170 мс, тап губився). Джерело `src`: декодоване
  зображення (lv_draw_buf, mapX/mapY під режим), кадр прихованого lv_gif на lv_layer_bottom (таймер 20 мс дивиться
  `lv_gif_t::last_call` — private header), кадр Lua (`luart::Context::wallpaper` — std::function(void* buf): display.cpp
  малює в прихований canvas на lv_layer_bottom, після render віддає &frontBuf; nullptr у __gc). prefs "wallpaper":
  mode/fit/color/image/script. `rom/apps/wallpaper` (Lua) — пункти за типом, файл через ui.pick_file. Меню: підкладки ITEM_BG_OPA 190.
- `NILKA_LITE` (27.12.2026, Cardputer Adv: ES8311, `codecOn/codecOff` в audio_esp.cpp): вихід і буфери є лише поки щось грає (`openOutput/closeOutput`),
  WAV до ~0,5 с — у пам'яті, IMA ADPCM моно (`Sound::adpcm`, 4 біти на кадр; скільки завгодно водночас). Довші й інші формати грають з файлу
  (`Sound::path`), потоків — не більше 2, третій витісняє той, якому лишилось найменше (`makeRoom`; `Stream::light`: моно-кільце 2048, стек 3,5 КБ).
  Системні звуки — без сталого таску: `watch()` на `os::background`, `playPending` — короткий таск. На слух не перевірено.
