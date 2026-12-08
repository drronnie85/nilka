# nilka — контекст проєкту

Мова спілкування: українська. Стиль: стисло, ітеративно.

## Що це
Власна прошивка «nilka» в стилі Lilka/KeiraOS, але на LVGL 9, для китайського клона
Waveshare ESP32-S3-Knob-Touch-LCD-1.8 — **JC3636K518CN**.
Залізо: ESP32-S3R8 (8MB OPI PSRAM), 16MB flash, ST77916 QSPI 360x360 (кругла), тач CST816 (I2C 0x15),
енкодер БЕЗ кнопки (тільки rotate + touch), підсвітка PWM GPIO47, другий чип ESP32 (аудіо/BT) — поки не чіпаємо.
Друга ціль — **Лілка v2** (ESP32-S3, ST7789 SPI 280x240 ландшафт, 10 кнопок, без тачу/енкодера).
Та сама ОС на обох; застосунки по можливості спільні (адаптуються під `caps()`/розмір/форму екрана).
Плати — `lib/nilka/src/boards/{knob,lilka_v2}.h`, вибір у `config.h` за `-DNILKA_BOARD_KNOB|_LILKA_V2`.

## Сусідні папки (тільки читати)
- `../keira20261208` — свіжа KeiraOS (референс архітектури: src/keira/app.h, appmanager.h, ksystem.cpp)
- `../lilka-sdk` — SDK Лільки (GPL-2.0: ідеї можна, копіювати код — тоді GPL)
- `../JC3636K518CN_knob_EN` — вендорське демо (Arduino, ESP32_Display_Panel, LVGL 8), схеми V1/V2

## Збірка
pioarduino (`platform = .../stable/platform-espressif32.zip`, Arduino core 4.x), потрібен PlatformIO Core >= 6.2.
- envs: `knob` (default), `lilka`. `pio run -e lilka` / `pio run -e knob -t upload` / `pio device monitor`
- `pio` не в PATH: `%USERPROFILE%\.platformio\penv\Scripts\pio.exe`. Запускати з PowerShell (під Git Bash
  pioarduino не бачить tool-esptoolpy).
- Після зміни build-прапорців — clean. НЕ редагувати platformio.ini під час збірки (pio чистить build посеред компіляції).
- ПК-симулятор: `powershell -File sim/run.ps1 [knob|lilka|both] [-Zoom 2]` — CMake + MSVC (VS C++ workload),
  LVGL з `.pio/libdeps/knob/lvgl`. Вивід у `build/sim`.

## Архітектура
- `lib/nilka` — SDK, апаратний шар БЕЗ LVGL (як lilka SDK): `nilka::display` — один інтерфейс, драйвер за платою
  через esp_lcd panel_io: `display_st77916.cpp` (QSPI, init з `st77916_init.inc`) або `display_st7789.cpp`
  (SPI+DC, MADCTL/офсет з boards/*.h); `backlight` (заглушка, якщо `NILKA_LCD_BL < 0`);
  touch/encoder компілюються лише при `NILKA_HAS_TOUCH/ENCODER`; `touch` (CST816, автосон вимкнено), `encoder`
  (НЕ квадратурний, а «bidi switch» як у вендора: A імпульсить за год., B — проти; опитування esp_timer 1 мс
  з антидребезгом, `NILKA_ENC_STEPS_PER_DETENT`).
- `nilka::input` (`input.h/.cpp`) — уніфікований ввід для Knob і Лілки (ціль: та сама ОС на обох, НЕ порт Keira).
  Плата в `config.h` задає `NILKA_HAS_KEYS/ENCODER/TOUCH` (+ `NILKA_KEY_PINS` для кнопок), `NILKA_DISPLAY_ROUND`.
  Таск 10 мс опитує залізо -> черга `Event`: KeyDown/Up/Repeat, Rotate(delta), TouchDown/Move/Up, Gesture
  (Tap, LongPress, Swipe*). Кожна подія має семантичну `Action`: Next/Prev (Rotate±, стрілки), Activate (Tap/A),
  Back (SwipeDown/B), Menu (LongPress/Start). `caps()` — що є на пристрої.
- `src/system/ui.*` — LVGL-порт: події вводу розбираються в LVGL-таску під Lock → `ui::setEventHandler`
  (потім — AppManager); ENCODER-indev (`ui::encoderIndev()`) для lv_group, POINTER-indev з `input.touchState()`.
  Інше: partial-буфери 360x40 у DMA RAM, byte-swap RGB565 у flush,
  окремий таск з `lv_timer_handler`, рекурсивний м'ютекс `ui::Lock` — будь-які lv_* ззовні тільки під ним.
- `nilka::os` (`os.h`) — шар ОС для спільного коду: millis/sleep/log/allocDma/startTask/RecursiveMutex/Queue.
  ESP: `os_esp.cpp`; ПК: `sim/sim_win32.cpp`. Спільний код (input, ui, застосунки) НЕ включає Arduino/FreeRTOS.
  ESP-файли SDK обгорнуті `#ifndef NILKA_SIM`. `keys.h/.cpp` — сирі кнопки (Лілка).
- Симулятор (`lib/nilka/src/sim/`): Win32 GDI вікно реалізує display/backlight/touch/encoder/keys + os на std::thread.
  Миша = тач (на круглому — лише в колі), колесо = енкодер (вниз = +), стрілки/Z/X/C/V/Backspace/Space = кнопки
  (на Knob стрілки емулюють енкодер). `src/main.cpp`: `main()` під NILKA_SIM, `setup()/loop()` на ESP.
- `src/apps/hello.*` — тестовий екран (дуга + число від енкодера, координати тачу).
- `tools/asm_flags.py` — middleware, що виключає ARM-асемблер LVGL (`lvgl/**/*.S`, neon/helium) зі збірки:
  на Xtensa він не потрібен, а асемблер падає на typedef із C-заголовків.

## Статус
- Knob: дисплей, тач, енкодер (1 клац = 1 крок) перевірені на залізі. Жести — не перевірені.
- Симулятор: збирається (MSVC, VS 2026 C++ workload) і малює обидва профілі коректно. run.ps1 — UTF-8 з BOM (PS 5.1).
- Лілка: збирається; після додавання env користувач написав «працює» (на залізі не перевіряв сам). Параметри (ST7789 80 МГц mode 3, MADCTL 0xA0, X-офсет 20, INVON).

## Далі
App/AppManager у стилі Keira на LVGL-екранах: життєвий цикл onCreate/onShow/onHide/onDestroy,
події енкодера (Rotate ±n) і тачу; без кнопки: «відкрити» = тап, «назад» = свайп вниз.
Потім круговий лаунчер з тактильно-подібною анімацією, налаштування, SD, Lua.
