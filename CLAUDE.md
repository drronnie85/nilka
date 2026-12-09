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
- Структура `src/` як у Keira: `system/` — ядро ОС (аналог `src/keira`: app, appmanager, ui, screen,
  `widgets/`), `apps/<name>/` — кожен застосунок у своїй папці (`launcher/`, `demos/<name>/`, `tests/<name>/`),
  `services/` — фонові сервіси (з'являться пізніше). Include від кореня `src`: `"system/app.h"`, `"apps/..."`.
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
- `src/system/widgets/menu.*` — `ui::Menu` (адаптивне меню, один API): круглий — карусель (pos у ‰ пункту, центр великий,
  сусіди scale/opa менші, ±2 видно, індикатор-дуга 330°..30° справа; тягнути пальцем + доводка, SHORT_CLICKED:
  центр = activate, сусід = select; анімація ease_out 180 мс); прямокутний — вертикальний список з підсвіткою
  (колір primary теми), scroll_to_view, тап = activate. `handle(e)` — Next/Prev/Activate з енкодера/кнопок
  (жести ігнорує: тач обробляє саме меню). Мітки — `fitLabel()`: ширина за текстом, а якщо не влазить — на вибраному пункті SCROLL_CIRCULAR, на інших
  фіксована ширина + висота в 1 рядок + LONG_DOT. setText/setIcon з тим самим значенням — no-op (інакше скидається прокрутка). `setBack(cb)` — пункт «назад» першим (у всіх меню, крім кореня; круглий — стрілка в кружечку, прямокутний — «< Back»);
  публічні індекси його не враховують (selected() == -1 на «назад»), вибір за замовчуванням — перший власний пункт.
  Створювати в App::screen(); App тримає unique_ptr, ~Menu лише
  видаляє анімацію (LVGL-об'єкти видаляє екран).
- `nilka::os` (`os.h`) — шар ОС для спільного коду: millis/sleep/log/allocDma/startTask/RecursiveMutex/Queue.
  ESP: `os_esp.cpp`; ПК: `sim/sim_win32.cpp`. Спільний код (input, ui, застосунки) НЕ включає Arduino/FreeRTOS.
  ESP-файли SDK обгорнуті `#ifndef NILKA_SIM`. `keys.h/.cpp` — сирі кнопки (Лілка).
- Симулятор (`lib/nilka/src/sim/`): Win32 GDI вікно реалізує display/backlight/touch/encoder/keys + os на std::thread.
  Миша = тач (на круглому — лише в колі), колесо = енкодер (вниз = +), стрілки/Z/X/C/V/Backspace/Space = кнопки
  (на Knob стрілки емулюють енкодер). `src/main.cpp`: `main()` під NILKA_SIM, `setup()/loop()` на ESP.
- `nilka::prefs` (`prefs.h`) — рядки/числа «простір/ключ» (ESP: NVS/Preferences, ключ ≤15 символів; sim: `nilka_prefs.txt`).
- `nilka::wifi` (`wifi_sta.h` — НЕ `wifi.h`: на Windows `<WiFi.h>` підхоплював би наш файл) — радіо, асинхронний скан,
  connect, State/Error. ESP: `wifi_esp.cpp` (Arduino WiFi, autoReconnect вимкнено, persistent(false)); sim: `sim/sim_wifi.cpp`
  (вигадані мережі; "nilka-home" пароль "password", "Coffee Free" відкрита, інші — Wrong password).
- `nilka::fs` (`filesystem.h` — НЕ `fs.h`: колізія з `<FS.h>` на Windows) — "/flash" (LittleFS, розділ "spiffs",
  форматується при збої) і "/sd" (FAT через esp_vfs_fat). TF на Knob: SDMMC 4-bit CLK4 CMD3 D0 5 D1 6 D2 42 D3 2
  (схеми V1/V2 однакові; вендорський pincfg.h бреше). Лілка: SDSPI на шині дисплея SPI2, CS 16 (шину ініціалізує дисплей,
  тому fs::begin() — в кінці nilka::begin()). API: list/stat/open/remove/mkdir/rename/info/mountSd, шляхи «пристроєві»,
  `native()` для fopen/LVGL. ESP — POSIX/VFS; sim — std::filesystem у `nilka_fs/{flash,sd}`.
- `src/services/network` — сервіс: пам'ятає enabled і паролі (prefs "wifi": `p<FNV-хеш SSID>`, `last`), зберігає пароль
  після успішного підключення, автопідключення до last з backoff 5..60 с; `holdAutoConnect()` — поки відкриті налаштування.
- `ui::post(fn)` (`ui.h`) — виконати наступним циклом LVGL; для open/close з колбеків віджетів екрана, що видаляється.
- `src/system/dialogs/textinput.*` — `ui::TextInput` (App): круглий — кільце символів (енкодер + тап, сторінки abc/ABC/123/#+=),
  прямокутний — lv_buttonmatrix з 2D-навігацією стрілками (A — натиснути, B — стерти, Select — сторінка, Start — OK).
- `nilka::net` (`net.h`) — неблокуючі TCP-сокети: ESP lwIP, sim winsock (лише 127.0.0.1, лінкується ws2_32).
- `src/system/shell/` — busybox-подібна оболонка, незалежна від транспорту (`shell::Output` + `Shell::exec(line)`):
  віртуальний корінь "/" з /flash, /sd; `> >>`; лапки. Аплети в `commands.cpp` (таблиця COMMANDS): ls cd pwd cat head
  hexdump wc echo touch mkdir rm rmdir mv cp df free uptime uname ifconfig wifi sleep clear reboot exit.
- `src/services/telnet` — сервер на 23 (один клієнт; зайвим — «busy»), вимкнений за замовчуванням (prefs "telnet":
  enabled, pass — відкрито). IAC WILL ECHO/SGA, посимвольний режим, ехо сервером, backspace, ^C, ^D, історія ↑↓,
  логін з паролем (3 спроби), idle 15 хв. Слухає при WiFi Connected (у sim — завжди). Таск 8 КБ.
  UI: Settings → Telnet (`apps/telnetconfig`: вкл/викл, пароль через TextInput, стан/адреса).
- `nilka::sys::reboot()`.
- `ui::MenuApp` (`system/menuapp.*`) — застосунок-меню: title + add(icon, text, cb) до відкриття, «назад» автоматично;
  пункти без cb — рядки інформації. `opener<T>()` — колбек «відкрити T». Версія ОС — `system/version.h`.
- `nilka::sys::info()` (`sysinfo.h`) — чип, ядра/МГц, flash/PSRAM, вільна RAM, MAC; `NILKA_BOARD_TITLE` у boards/*.h.
- Лаунчер (корінь): Files, Settings (MenuApp: WiFi, Telnet), About (MenuApp: Program / Board — сторінки будуються при відкритті).
  Демо dial/list/screeninfo з лаунчера прибрано (код лишився).
- Застосунки: `apps/settings`, `apps/about`, `apps/filemanager` (корінь Flash/SD, кожна папка — окремий App у стеку; деталі: розмір/перейменувати/
  видалити; «New folder»), `apps/wificonfig` (вкл/викл, скан, підключення, деталі/забути — довгий тап / Start), `apps/launcher` (LauncherApp — корінь, таблиця `entries` {icon, name, factory} -> Menu),
  `apps/demos/dial` (дуга на весь екран, ADV_HITTEST), `apps/demos/list` (20 пунктів),
  `apps/tests/screeninfo` (safe-рамка, події вводу).
  Шрифти Montserrat 14/20/28/48 — лише латиниця (кирилиця — пізніше, свої шрифти).
- `tools/asm_flags.py` — middleware, що виключає ARM-асемблер LVGL (`lvgl/**/*.S`, neon/helium) зі збірки:
  на Xtensa він не потрібен, а асемблер падає на typedef із C-заголовків.

## Статус
- Knob: дисплей, тач, енкодер (1 клац = 1 крок) перевірені на залізі. Жести — не перевірені.
- AppManager: перевірено в симуляторі на обох профілях (відкриття, Back, фокус, свайп лише від краю).
- Симулятор: збирається (MSVC, VS 2026 C++ workload) і малює обидва профілі коректно. run.ps1 — UTF-8 з BOM (PS 5.1).
- Лілка: збирається; після додавання env користувач написав «працює» (на залізі не перевіряв сам). Параметри (ST7789 80 МГц mode 3, MADCTL 0xA0, X-офсет 20, INVON).

- Menu: збирається (sim + ESP); користувач бачив «...» замість тексту — виправлено fitLabel, ще не перевірено.

- Telnet + shell: збирається (sim + обидва ESP), не перевірено.
- ФС + файловий менеджер: збирається (sim + обидва ESP), не перевірено.
- WiFi: збирається (sim + обидва ESP), не перевірено ні в симуляторі, ні на залізі.

## Далі
Адаптивні компоненти: заголовок, редактор значення (дуга / слайдер), діалог;
налаштування (яскравість). Потім кирилиця, SD, Lua.
