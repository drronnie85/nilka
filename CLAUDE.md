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
  (Tap, LongPress, свайпи). Свайпи за зонами (відносно центру, ‰): From{Top,Bottom,Left,Right} — старт у крайовій
  зоні (>550) і рух усередину; To{...} — старт у центрі (<350), кінець у крайовій; інакше Swipe{Up,...}.
  `swipeDirection()` зводить усе до напрямку. Кожна подія має семантичну `Action`: Next/Prev (Rotate±, стрілки),
  Activate (Tap/A), Back (FromTop / B), Menu (LongPress/Start). `caps()` — що є на пристрої.
- `src/system/ui.*` — LVGL-порт: події вводу розбираються в LVGL-таску під Lock → `AppManager::dispatch`;
  необроблені Rotate/стрілки/A -> ENCODER-indev (`ui::encoderIndev()`) для lv_group, POINTER-indev з `input.touchState()`.
  Інше: partial-буфери 360x40 у DMA RAM, byte-swap RGB565 у flush,
  окремий таск з `lv_timer_handler`, рекурсивний м'ютекс `ui::Lock` — будь-які lv_* ззовні тільки під ним.
  Тема — lv_theme_default dark.
- `src/system/screen.*` — `ui::screen()`: w/h, round, `safe` (на круглому — вписаний квадрат 254x254), caps.
- `src/system/app.h` + `appmanager.*` — `ui::App`: власний lv-екран, `content()` (контейнер у safe-зоні),
  `screen()` (весь екран), своя `lv_group` (віджети з onCreate додаються автоматично), колбеки
  onCreate/onShow/onHide/onDestroy/onEvent(→bool). `AppManager`: стек, start(root)/open/close, анімації
  відкриття OVER_TOP (новий виїжджає знизу поверх), закриття — за жестом (FromTop -> OUT_BOTTOM: застосунок
  з'їжджає, під ним попередній; інші свайпи — у свій бік), кнопкою/close() — OUT_BOTTOM; подія -> верхній app, необроблений Back закриває його (корінь — ні). App видаляється
  в LV_EVENT_DELETE свого екрана (після анімації), тож close() безпечний з onEvent/колбеків. Доступ до
  приватного — через `struct AppAccess` (friend).
- `nilka::os` (`os.h`) — шар ОС для спільного коду: millis/sleep/log/allocDma/startTask/RecursiveMutex/Queue.
  ESP: `os_esp.cpp`; ПК: `sim/sim_win32.cpp`. Спільний код (input, ui, застосунки) НЕ включає Arduino/FreeRTOS.
  ESP-файли SDK обгорнуті `#ifndef NILKA_SIM`. `keys.h/.cpp` — сирі кнопки (Лілка).
- Симулятор (`lib/nilka/src/sim/`): Win32 GDI вікно реалізує display/backlight/touch/encoder/keys + os на std::thread.
  Миша = тач (на круглому — лише в колі), колесо = енкодер (вниз = +), стрілки/Z/X/C/V/Backspace/Space = кнопки
  (на Knob стрілки емулюють енкодер). `src/main.cpp`: `main()` під NILKA_SIM, `setup()/loop()` на ESP.
- `src/apps/demo.*` — HomeApp (корінь, кнопки), DialApp (дуга на весь екран, ADV_HITTEST), InfoApp (safe-рамка, події).
  Шрифти Montserrat — лише латиниця (кирилиця — пізніше, свої шрифти).
- `tools/asm_flags.py` — middleware, що виключає ARM-асемблер LVGL (`lvgl/**/*.S`, neon/helium) зі збірки:
  на Xtensa він не потрібен, а асемблер падає на typedef із C-заголовків.

## Статус
- Knob: дисплей, тач, енкодер (1 клац = 1 крок) перевірені на залізі. Жести — не перевірені.
- AppManager: перевірено в симуляторі на обох профілях (відкриття, Back, фокус, свайп лише від краю).
- Симулятор: збирається (MSVC, VS 2026 C++ workload) і малює обидва профілі коректно. run.ps1 — UTF-8 з BOM (PS 5.1).
- Лілка: збирається; після додавання env користувач написав «працює» (на залізі не перевіряв сам). Параметри (ST7789 80 МГц mode 3, MADCTL 0xA0, X-офсет 20, INVON).

## Далі
Адаптивні компоненти (список/меню: карусель на круглому, список на прямокутному; заголовок; редактор значення;
діалог), лаунчер на списку, налаштування (яскравість). Потім кирилиця, SD, Lua.
