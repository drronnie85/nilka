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
- envs: `knob` (default), `lilka`, `lilka_enc`, `headless`. `pio run -e lilka` / `pio run -e knob -t upload` / `pio device monitor`
- `pio` не в PATH: `%USERPROFILE%\.platformio\penv\Scripts\pio.exe`. Запускати з PowerShell (під Git Bash
  pioarduino не бачить tool-esptoolpy).
- Після зміни build-прапорців — clean. НЕ редагувати platformio.ini під час збірки (pio чистить build посеред компіляції).
- ПК-симулятор: `powershell -File sim/run.ps1 [knob|lilka|both] [-Zoom 2]` — CMake + MSVC (VS C++ workload),
  LVGL з `.pio/libdeps/knob/lvgl`. Вивід у `build/sim`.
  Сценарій без людини: `nilka_sim_knob.exe --zoom 1 --script "wait 1500; enc 1; tap X Y; drag X1 Y1 X2 Y2; press X Y; release; key I; shot f.bmp; quit"`
  (кадр у BMP — для налагодження UI Claude-ом).
  Після оновлення LVGL — видалити `build/sim` (у пакета старі дати файлів, MSBuild не перекомпілює -> LNK2019).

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
  зоні (>550) і рух усередину; To{...} — старт у центрі (<350), кінець у крайовій; TopToBottom/BottomToTop/LeftToRight/RightToLeft — від крайової зони до протилежної; інакше Swipe{Up,...}.
  `swipeDirection()` зводить усе до напрямку. Кожна подія має семантичну `Action`: Next/Prev (Rotate±, стрілки),
  Activate (Tap/A), Back (TopToBottom — повний свайп згори донизу / B), Menu (LongPress/Start). `caps()` — що є на пристрої.
- Ривок енкодером (12.2026; `pollFlick` у input.cpp, будь-який енкодер): праворуч — KeyDown A, ліворуч — B, будь-де в ОС (`e.spin`). Після 500 мс
  тиші весь рух >= 5 кроків за <= 350 мс в один бік, тоді 350 мс тиші; межі — із запису рук користувача. Кроки притримуються, доки не ясно
  (крок одразу — Rotate з delta 0: лише вібро й пробудження; повільний крок — за 70 мс; довгий рух — усе притримане одним Rotate). Гра, що керує
  енкодером, вимикає: `App::spinGestures()`, Lua `nilka.spin_gestures = false` (asteroids, cat), клавіатура (TextInput). Користувач — Параметри -> Система -> Жести кільця (особисте "input"/"spin", `ui::spinGestures()`, Lua `ui.spin_gestures()`).
  На lilka_enc (є кнопка, інший енкодер) межі НЕ перевірено.
- Структура `src/` як у Keira: `system/` — ядро ОС (аналог `src/keira`: app, appmanager, ui, screen,
  `widgets/`), `apps/<name>/` — кожен застосунок у своїй папці (`desktop/`, `demos/<name>/`, `tests/<name>/`),
  `services/` — фонові сервіси (з'являться пізніше). Include від кореня `src`: `"system/app.h"`, `"apps/..."`.
- `src/system/ui.*` — LVGL-порт: події вводу розбираються в LVGL-таску під Lock → `AppManager::dispatch`;
  необроблені Rotate/стрілки/A -> ENCODER-indev (`ui::encoderIndev()`) для lv_group, POINTER-indev з `input.touchState()`.
  Інше: partial-буфери 360x20 у DMA RAM, byte-swap RGB565 у flush,
  окремий таск з `lv_timer_handler` (стек 16 КБ: 8 КБ переповнювались — тихо псували купу, падіння в чужих мʼютексах; `os::stackFree()` — запас), рекурсивний м'ютекс `ui::Lock` — будь-які lv_* ззовні тільки під ним.
  Тема — lv_theme_default dark.
- `src/system/screen.*` — `ui::screen()`: w/h, round, `safe` (на круглому — вписаний квадрат 254x254), caps.
- `src/system/app.h` + `appmanager.*` — `ui::App`: власний lv-екран, `content()` (контейнер у safe-зоні),
  `screen()` (весь екран), своя `lv_group` (віджети з onCreate додаються автоматично), колбеки
  onCreate/onShow/onHide/onDestroy/onEvent(→bool). `AppManager`: стек, start(root)/open/close, анімації
  відкриття OVER_TOP (новий виїжджає знизу поверх), закриття — за жестом (TopToBottom -> OUT_BOTTOM: застосунок
  з'їжджає, під ним попередній; інші свайпи — у свій бік), кнопкою/close() — OUT_BOTTOM; подія -> верхній app, необроблений Back закриває його (корінь — ні). App видаляється
  в LV_EVENT_DELETE свого екрана (після анімації), тож close() безпечний з onEvent/колбеків. Доступ до
  приватного — через `struct AppAccess` (friend).
- `src/system/widgets/menu.*` — `ui::Menu` (адаптивне меню, один API): круглий — карусель (pos у ‰ пункту, центр великий,
  сусіди scale/opa менші, ±2 видно, індикатор-дуга 330°..30° справа; тягнути пальцем + доводка, SHORT_CLICKED:
  центр = activate, сусід = select; анімація ease_out 180 мс); прямокутний — вертикальний список з підсвіткою
  (колір primary теми), scroll_to_view, тап = activate. `handle(e)` — Next/Prev/Activate з енкодера/кнопок
  (жести ігнорує: тач обробляє саме меню). Мітки — `fitLabel()`: ширина за текстом, а якщо не влазить — на вибраному пункті SCROLL (туди-назад, паузи 2 с — шаблон style anim), на інших
  фіксована ширина + висота в 1 рядок + LONG_DOT. Підкладка вибраного (`hl`) — окремий об'єкт під
  пунктами. Карусель НЕ вживає transform_scale (ARGB-шар + попіксельне перетворення): пункт не в центрі схований, замість
  нього `ScaledView` (`widgets/scaledview.*`) — маски A8 міток (картинка — ARGB), зняті раз (`changed()` — лише коли вміст
  справді змінився), стиснуті своїм білінійним кодом під масштаб кадру; LVGL лише накладає їх кольором мітки. `ui::Title`
  на круглому — так само готова маска. Прокрутка Settings на Knob: 124 -> 61 мс/кадр (темна), 169 -> 82 («Воно», Lua-шпалери). setText/setIcon з тим самим значенням — no-op (інакше скидається прокрутка). `setBack(cb)` — пункт «назад» першим (у всіх меню, крім кореня; «< Back» на обох);
  енкодер на ньому: швидкий рух далі (5 кроків, перерви < 300 мс, початий на «назад») — як тап, решту руху ковтає `ui::ignoreSpin`; лише коли жести енкодера увімкнено;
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
- Оверлеї на `lv_layer_top()` (над усіма екранами, переживають анімації): `system/statusbar.*`. Віджет — Lua-застосунок,
  що малює себе сам (`rom/share/statusbar/*.lua`: memory psram fps clock extension wifi bluetooth battery; пакети —
  `statusbar/` архіву -> /usr/share/statusbar; свої — ~/.local/share/statusbar): `Context::widget` — display.* на прозорому
  ARGB8888 полотні WIDGET_W x WIDGET_H (140 x 18, без застосунку; render() під Lock віддає кадр `setFrame`: обрізати прозорі
  краї по ширині, порівняти зі старим, lv_image у пігулці). Хост — C++ таск "statusbar" (24 КБ PSRAM, від імені сеансу):
  кожен віджет — свій lua_State (`luart::open` + runFile без циклу), кадри веде хост (`luart::frame`: nilka.init/update/draw,
  період з nilka.fps, за замовч. 1); ліміт кадру 3 с (aborted за `busy`, різниця часу — знакова; render чекає ui::Lock — LVGL тримає його весь рендер) — віджет зупиняється, повтор через 30 с. Де стоїть — налаштування
  хоста: особисте "statusbar" left/center/right (id через кому; чого немає — вимкнено, нове з пакета теж), `setLayout` —
  наживо (`layoutSerial`); зміна @config (`luart::configSerial()` у saveConfig) — перезапуск лише того віджета.
  `statusbar::reload()` — новий таск (поколінням `hostGen`; кадри старого ігноруються): вхід (applyPersonal), pkg install/remove.
  Круглий: пігулки на невидимому `srcScr`, знімок -> `bent()` — полярне відображення по дузі r = R-17 (середина на куті,
  верх назовні), ox/oy — точка дуги в картинці; зсув до 1.5° — лише перенос. Бічна група — до LIMIT 1.40 рад, що не
  влізло — з дальнього краю ховається, замість нього «...»; прямокутний — смужка `statusbar::HEIGHT` = 20 зверху
  (AppManager ставить екрану pad_top і зменшує content()), так само «...». Розкладка — раз за цикл LVGL (`relayoutSoon`).
  Settings -> Екран -> Статусбар (`rom/apps/statusbar`): підписи груп (`m:separator(text)`) «Ліворуч / По центру /
  Праворуч / Вимкнено», тап — `appconfig.menu` (Налаштування | Деталі), довгий тап — `m:move` (наживо). Індикатори — `rom/lua/indicators.lua`.
  `App::setWallpaper(false)` у конструкторі — без шпалер під екраном (Lua-полотно: інакше Lua-шпалери рендерились би й під грою).
  `App::setFullscreen(true)` у конструкторі — без статусбару (dial; Lua — `nilka.fullscreen = true`). За замовчуванням: ліворуч пам'ять
  (число), PSRAM і FPS вимкнено; центр годинник; праворуч розширення, WiFi, BT, батарея (значок). Поки pushFrame передає кадр (`direct`), LVGL-таск не викликає
  lv_timer_handler — інакше рендерив би в ті самі буфери (артефакти, коли статусбар видно). Віджети застосунків `statusbar::add/setText/remove`,
  Lua `statusbar.add(text, align)` -> w:set/w:remove (__gc). USB — батарейка з блискавкою. FPS (за замовч. off) — max(кадри LVGL, кадри pushFrame) за секунду (`ui::frameCounters`). pushFrame передає напряму область кадру мінус
  `statusbar::covered()` (круглий — рамки повернутих віджетів, прямокутний — смужка), під віджетами — лише якщо пікселі там змінились
  (хеш пікселів під кожним віджетом; копії пікселів не тримати — це внутрішня RAM) — інвалідує і одразу lv_refr_now (складає LVGL; тому стек "lua push" 16 КБ; з -O2 LVGL 10 замало); зсув кадру — з координат canvas. `system/notify.*` — `ui::notify(text, ms)`
  з будь-якого таску: пігулка знизу, черга; Lua `ui.notify(text [, ms])`. pushFrame змішує пігулку в кадр сам
  (знімок, див. шпалери нижче). Сервіс network при підключенні: `timesync::start()` + notify.
- Точка налаштування WiFi (`src/services/portal`, 12.2026): AP+STA (`wifi::startAp`, WPA2, ім'я = hostname, пароль prefs "wifi"/"appass",
  типовий `nilka-setup`), DNS на все -> наша адреса (`net::listenUdp`), DHCP option 114, сторінка на 80 (web тим часом не слухає;
  спільний HTTP — `services/web/httputil.*`). Зміна мережі — з паролем root (checkRemote). Коли піднімати — `network::fallbackTick`:
  "wifi"/"fallback" (типово лише без `NILKA_HAS_DISPLAY`; там і "enabled" типово 1): немає збереженої — 3 с, не підключається — 60 с;
  прибирає після підключення (30 с, якщо сторінкою користувались). Поки сторінка зайнята (`portal::busy`), автопідключення
  стоїть — воно перекидало б канал точки. Таск 8 КБ PSRAM. Sim: AP — прапорець, сторінка 127.0.0.1:80/8080. На залізі НЕ перевірено.
- `nilka::timesync` — POSIX TZ у prefs "clock"/"tz" (за замовч. Київ), SNTP (configTzTime) після підключення; до синхронізації
  часу нема (годинник сховано). sim — час ПК. `nilka::battery` — `NILKA_BATTERY_PIN/MUL/DIV` (`computer()` — ПК на USB або usbdrive -> у віджеті значок USB замість батарейки; Лілка: GPIO3, 33k/100k; Knob: GPIO1 = BATT_ADC,
  10k/10k від лінії 5V — понад 4.4 В `external()` = USB; інакше — `HWCDC::isPlugged()` (SOF від ПК; зарядку без даних Лілка не бачить)), 3.2..4.1 В, -1 — немає. `sys::freeHeap()` — внутрішня RAM.
- LVGL 9.3 баг: `LONG_DOT` до першого set_text — перші байти тексту підміняються «Text». Спершу текст, потім режим.
- `ui::post(fn)` (`ui.h`) — виконати наступним циклом LVGL; для open/close з колбеків віджетів екрана, що видаляється.
- `src/system/dialogs/ask.*` — `ui::ask(title, text, cb(bool), defaultYes = true)` / `makeAsk` (не відкриває): заголовок+текст на підкладці, кнопки в ряд Так (зелена) / Ні (червона) у групі застосунку,
  колбек через ui::post ПІСЛЯ закриття, Back — без колбека. `system/dialogs/colorpicker.*` — `ui::pickColor(title, rgb, cb)`:
  зразок #RRGGBB + смуги H (веселка з 6 двоточкових градієнтів — LV_GRADIENT_MAX_STOPS 2) / S / V (lv_slider поверх), OK;
  енкодер і ←→ змінюють вибрану смугу (вибрати — тап), без змін повертає рівно початковий колір; Lua `ui.pick_color`; шпалери —
  «Колір»/«Тло». Lua `ui.ask` -> true/false/nil. Підтвердження (за замовч. «Ні»):
  видалення файлу/папки (`fs::removeAll` — з усім вмістом), забути мережу, забути колонку.
- `src/system/dialogs/textinput.*` — `ui::TextInput` (App): круглий — кільце символів (енкодер + тап, сторінки abc/ABC/123/#+=),
  прямокутний — lv_buttonmatrix з 2D-навігацією стрілками (A — натиснути, B — стерти, Select — сторінка, Start — OK).
- Розкладки клавіатури (`system/keyboard.*`, 12.2026): Lua-файл лише з даними (`system/luadata.*` — спільний завантажувач з темами):
  name, short, rows, ring, upper; ~/.local/share/keyboards > /usr/share/keyboards (пакети: keyboards/, `kind = "keyboard"`) > /rom/share/keyboards
  (en, uk). Особисте "keyboard": off (список вимкнених — нова працює одразу), last. TextInput: кнопка з short перемикає по колу (одна
  розкладка — кнопки немає), masked — з en; дії кнопок сітки — `acts`, не за текстом. Settings -> Система -> Клавіатура. `rows` згодом —
  і для фізичної клавіатури. Перекладу інтерфейсу пакет не додає (рішення користувача).
- Bluetooth-клавіатура (`nilka::blekbd`, 12.2026; `NILKA_HAS_BLEKBD` = є екран): свій HOGP-клієнт на NimBLE (не esp_hidh: падає на assert при
  збоях), розбір звітів — `hidreport.*` (масив і NKRO), клавіші — в `nilka::kbd`. Таск "blekbd" (6 КБ PSRAM), prefs "blekbd": on (типово 0), addr, type,
  name. Пам'ять BLE резервується при старті (`bleInUse()` читає NVS), тому увімк./вимк. — перезапуском. Контролер урізано (`startStack`), пули NimBLE —
  у PSRAM (`-Wl,--wrap=nimble_mem_*` у platformio.ini). Ядро зібране
  з BLE_EXT_ADV: реклама — `BLE_GAP_EVENT_EXT_DISC`. Усе, що пише ключі NimBLE (NVS) з таску, — в os::runInternal. Поза сполученням ключ мусить
  лишитись той самий (`sameKey`), інакше чужий пристрій з адресою клавіатури сполучився б мовчки (Just Works) і друкував: клавіші — лише після
  перевірки (`live`), помилка "pair it again". Відмовляти в записі через ble_hs_cfg.store_write_cb пробували — підміну не спинило.
  Lua `btkeyboard.*`, UI — `rom/apps/bluetooth`. Перевірено на Knob з клавіатурою-стендом (друга плата): код, неправильний код, забути, перезапуски
  обох, підміна; зі справжньою клавіатурою — НЕ перевірено. `os::LargeAllocator<T>` (PSRAM) — для контейнерів std (рядки `Vt` термінала).
- `nilka::net` (`net.h`) — неблокуючі TCP-сокети: ESP lwIP, sim winsock (лише 127.0.0.1, лінкується ws2_32).
- `src/system/shell/` — busybox-подібна оболонка, незалежна від транспорту (`shell::Output` + `Shell::exec(line)`):
  віртуальний корінь "/" з /flash, /sd; `> >>`; лапки. Аплети: `commands.cpp` (COMMANDS) + cmd_text/cmd_proc/cmd_net (див. нижче).
- `src/services/telnet` — сервер на 23, типово ВИМКНЕНИЙ (prefs "telnet"/enabled; для тестів sim telnet-ом — `telnet/enabled` = 1 у nilka_prefs.txt). IAC WILL ECHO/SGA,
  посимвольний режим, ехо сервером, вхід login:/Password: користувачем ОС (3 спроби), idle 15 хв. Слухає при WiFi Connected (у sim — завжди).
- `src/services/ssh` — SSH-2 сервер (порт 22, sim — ще й 2222, за замовч. увімкнений, prefs "ssh"/enabled; ключі хоста там само:
  ed25519 = seed, ecdsa = priv||pub, hex — читає лише root: secretPref, rom/bin/prefs.lua). `transport.*` — пакети, KEX (curve25519,
  nistp256, strict kex), шифри (aes-gcm, aes-ctr + hmac-sha2-256[-etm]), rekey лише за запитом клієнта; `ssh.cpp` — вхід (пароль
  `users::checkRemote` / ключ з ~/.ssh/authorized_keys, рядки з опціями не діють), один канал: shell з pty -> Terminal, exec -> таск
  "cmd" (24 КБ PSRAM, uid користувача) через `Pipe` (pipe.h); `scp.cpp` — старий `scp -O`; `sftp.cpp` — SFTP v3
  (subsystem, той самий таск/uid/Pipe; до 6 відкритих файлів на сеанс, простій сеансу рахується). RSA свідомо немає: ed25519/ecdsa.
  `ssh-copy-id` працює (для нього — sh -c, exec, umask/chmod-заглушки, tail -c). Зворотний тиск: команда чекає в
  `Pipe::throttle` (16 КБ), Terminal — через `Output::throttle()` лише в таску "cmd" (inJob), поза м'ютексом TermOut. Крипто — `pkcrypto.h`:
  ESP PSA/esp_aes (crypto_esp.cpp), sim CNG, Ed25519/X25519 — свій `ed25519.cpp` (PSA Ed25519 не вміє). Вхід ~1.2 с, ~110 КБ/с.
  Перевірка: OpenSSH-клієнт (усі шифри/KEX, scp -r з порівнянням, RekeyLimit, зіпсовані пакети) у sim і на залізі (12.2026).
- `nilka::sys::reboot()`. `os::reallocLarge` (PSRAM), `os::startTask` — fn може повернутись (таск видаляється сам).
- Lua 5.4 (`mischief/lua @0.1.1`, MIT; у sim — бібліотека з `.pio/libdeps/knob/lua`, з `-DARDUINO_ARCH_ESP32` лише для неї,
  бо файловий I/O там під цим макросом). `src/system/lua/runtime.*` — `luart::open(Context{out, aborted, cwd})`, хук
  одноразовий: таск "lua watch" (2 КБ PSRAM, prio 5) раз на 100 мс взводить його всім станам (yield 1 мс + переривання;
  постійний хук LUA_MASKCOUNT робив Lua 5.4 вдвічі повільнішою), print/io.write -> `shell::Output`, os.exit, шляхи пристрою
  в io.open/io.lines/dofile/loadfile/os.remove/os.rename (io.open/io.lines — і віртуальні /proc, /dev/null: fs::virtualOpen -> luaL_Stream), package.path — див. нижче.
  `modules.cpp`: sys (millis sleep log version board info reboot; `sys.log(...)` — у Serial), fs (list exists is_dir size mkdir remove rename path cwd),
  wifi (state ip ssid rssi), ui (alert/menu/input — блокують скрипт; відкривають App, чекають `App::setOnClose`).
  `display.cpp`: полотно — перший виклик display.* відкриває CanvasApp; два буфери кадру в PSRAM (`os::allocFrame`,
  вирівняно на 64) у форматі LV_COLOR_FORMAT_RGB565_SWAPPED (порядок байт панелі; потрібен LVGL >= 9.3): задній —
  ціль малювання (прихований lv_canvas), передній — видимий lv_canvas для LVGL при анімації/перекриттях. Малювання через
  lv_canvas_init_layer + lv_draw_* під Lock, pixel/clear — напряму в буфер (значення переставлені). render() чекає
  попередню передачу, МІНЯЄ буфери місцями (лише data-вказівники в lv_draw_buf_t, без invalidate; задній стає stale —
  перша операція не-clear копіює останній кадр) і віддає таску "lua push" (core 1 — разом з LVGL і ISR SPI; з core 0 був panic у spi_bus_lock_bg_exit:
  нова передача стартувала, поки ISR попередньої ще не вийшов; prio 2; скрипт "lua" — core 0) — тепер це гарантує драйвер: Display::drawBitmap/writeCmd через `lcdcore::run`
  (lib/nilka/src/lcd_core*: з іншого ядра — помічник "lcd", 3 КБ внутр., prio 10, на ядрі дисплея; так падали кадри
  шпалер з таску "wallpaper" на core 0 і lv_refr_now знімків з тасків оболонки — IDLE1, spi_bus_lock_bg_exit) -> `ui::pushFrame`: Lock лише
  на старті (flushCb LVGL чекає, поки йде передача), кадр шматками по 20 рядків (BUF_LINES) memcpy у буфери LVGL (внутрішня DMA-RAM,
  подвійна буферизація; без перестановки байт — кадр уже swapped). DMA прямо з PSRAM (`psram_dma_direct`) ПРОБУВАЛИ:
  "E spi_master: DMA TX underflow" — PSRAM не встигає за QSPI, шина ламається. Не повертатись.
  Max transfer — 40 рядків (межа GPSPI ~32 КБ); буфери LVGL — 20 рядків (економія внутрішньої RAM). pushFrame — тайм-аут 500 мс.
  Дельта: кожен буфер пам'ятає фон (останній clear) і рамку «чорнила» (усе поверх фону, з запасом 2 px); clear тим
  самим кольором стирає лише чорнило, лінива копія — лише чорнило обох буферів, render передає join(чорнило кадру,
  чорнило показаного) — `ui::pushFrame(scr, px, area)`. Інший фон / невдала передача (forceFull) — повний кадр.
  Кадр без змін не передається.
  З дельтою (bounce): fps=30 -> 30 d13 r2 p7-9; fps=60 -> 48-52 d17-20 r2 p13.
  show_fps: fps, u/d/r — update/draw/render, p — передача (мс). Вузьке місце — пропускна здатність PSRAM (кадр 260 КБ):
  синхронно 23 fps d23 r20; асинхронно з memcpy 23 fps d20 r22 p29 (таски заважали один одному через PSRAM).
  З обміном буферів: 30 fps (стеля nilka.fps) d16 r2 p22; з fps=60: 33 fps d20 r10 p30 (знову ділять PSRAM).
  RGB565_SWAPPED + memcpy (без swap): fps=30 -> 30 d15 r2 p17; fps=60 -> 39 d23 r2 p20. Тепер межа — малювання (d). API: width/height/round, rgb, clear, pixel, line, rect/fill_rect, circle/fill_circle, arc, text
  (size 14/20/28/48, align), text_size, render. Back закриває полотно -> `Context::killed` (тихе завершення);
  кінець скрипта закриває полотно (__gc). Полотно за замовчуванням — звичайний App (статусбар видно; на прямокутному
  display.height = h-20), `nilka.fullscreen = true` до першого display.* — на весь екран. Закрили полотно (Back/свайп) —
  консоль luarunner теж закривається (назад у файловий менеджер).
  Спрайти (display.cpp): `image.load(path [, transparent])` — BMP 8/16/24/32 біт (bitfields, альфа<128 — прозоро),
  у PSRAM, формат буфера; `image.rotate(img, deg [, blank])`, `img.width/height`, `img:free()`, `display.image(img, x, y)` —
  пряма копія в задній буфер із прозорим кольором. Координати всіх display.* — цілі або дробові (floor).
  `keira.cpp` — сумісність з Lua API KeiraOS (свої реалізації імен): lilka = nilka, display.color565/fill_screen/
  queue_draw/draw_*/print з курсором, resources.load_image/rotate_image/delete, util.time/exit/…, math.clamp/norm/dist/
  rotate/…, buzzer/audio — заглушки. climate (пакет у nilka_pkgs) — кондиціонери HA через MQTT (fullscreen; брокер — @config host/port/user/pass,
  іконка icon.png; стан
  `nilka/climate/<id>/state` retain рядками key=value, команди `.../set/hvac_mode|temperature|fan_mode` з затримкою 700 мс,
  `nilka/climate/refresh`; міст у HA — автоматизація `ha_automation.yaml`; у HA користувача: climate.livingroom_ac,
  climate.bedroom_ac — SmartIR/Broadlink, Mosquitto). Гра asteroids (пакет; Keira, автор and3rson) — майже без змін + керування Knob
  (енкодер — поворот, тап — постріл/старт, утримання — тяга). craters (пакет) — карта OSM (кеш тайлів —
  fs.cache_dir()/tiles) + вибух за тапом, воронки в state {lat, lon, r у метрах}; capture_back (C/D — масштаб). luarunner закриває консоль після скрипта з полотном.
  `controller` (теж у display.cpp, бо події отримує CanvasApp::onEvent -> InputState під ui::Lock): лише опитування, як у
  Keira — get_state() (відкриває полотно) -> up..start {pressed, just_pressed, just_released} з попереднього виклику,
  rotate, touch {.., x, y}, gesture ("tap", "from_top"...), swipe (напрямок), next/prev (кроки, числа),
  activate/back/menu (bool); caps(). Back закриває полотно, якщо не `nilka.capture_back = true` (читається в get_state/render;
  тоді гра виходить сама). Демо `data/lua/input.lua`.
  Прелюдія на Lua (PRELUDE у runtime.cpp): `nilka.init/update(dt)/draw` — якщо визначені, після основного коду цикл кадрів
  (`nilka.fps` = 30; лічильник FPS — у статусбарі, `show_fps` прибрано), після draw — display.render(); `state` — з `<скрипт>.state` (Lua-таблиця
  "return {...}"; немає файлу — nil, як у Keira), зберігається при виході (навіть після помилки, без хука), `state.save([path])/load([path])/reset()` через метатаблицю.
  Перевірка прелюдії без симулятора: хостовий lua.exe з тих самих джерел (CMake, lua.c).
  Скрипти НЕ в LVGL-таску. Помилки Lua — longjmp: C++-об'єкти в обгортках лише в блоках без викликів, що кидають.
  Shell: `lua` (REPL через `Shell::mode`), `lua -e CODE`, `lua FILE ARGS`; ^C у telnet — `Shell::interrupted` (підгляд у сокет),
  ^D — вийти з REPL; стек telnet 24 КБ. `apps/luarunner` — консоль (таск 24 КБ, Back перериває); файловий менеджер
  запускає `.lua` тапом (і «Run» у деталях). Скрипти (hello, bounce) — у `data/lua/` -> /flash/lua: `pio run -e knob -t uploadfs`
  (`board_build.filesystem = littlefs`; перезаписує весь розділ), sim/run.ps1 копіює `data/` у `nilka_fs/flash`
  і запускає симулятор з кореня репозиторію.
- Звук (`NILKA_HAS_AUDIO/BUZZER/VIBRO` у boards/*.h, `#ifndef` — можна вимкнути -D...=0; програми питають `available()`):
  `nilka::audio` (`audio.cpp` — мікшер 8 голосів 44100 стерео: звуки WAV PCM 8/16 у PSRAM з лінійною інтерполяцією, тони
  square/sine/triangle/saw/noise, обвідна проти клацань; таск "audio" core 0 prio 5; тиша > 1 с — вихід вимикається;
  бекенд `audio_backend.h`: `audio_esp.cpp` I2S std / `sim/sim_audio.cpp` waveOut, winmm). Knob: PCM5100, BCK39 WS40 DIN41,
  перемикач джерела CH445P на GPIO0 (`NILKA_AUDIO_SEL_LEVEL` = 1 — S3, перевірено; навушники грають), XSMT ЦАП — на
  співпроцесорі (IO32). Лілка: BCLK42 LRCK1 DOUT2. `nilka::buzzer` — мелодії як Keira ((60000/tempo)/|size|, <0 — x1.5), вихід LEDC
  (Лілка GPIO11) або емуляція квадратом через audio (Knob, sim). `nilka::vibro` — DRV2605 (0x5A, на I2C тачу, LRA, бібліотека 6;
  play(effect), pulse(ms, сила) через RTP + esp_timer; автокалібрування на Knob не проходить ні як LRA, ні як ERM
  (0xe8/0xec) -> LRA open loop на `NILKA_VIBRO_LRA_HZ` = 205 (підібрано на дотик скриптом `data/lua/vibro.lua`, `vibro._reg`));
  sim — лог. Lua (`lua/sound.cpp`): audio/buzzer/vibro з `.available`,
  `notes.*`, `sys.has()`; кінець скрипта — `stopSound()`. Keira: resources.load_audio -> WAV, audio.set_volume/... .
  `ui.menu(title, items, fn)` — меню не закривається, fn(i) на вибір (true — закрити). 
  `system/feedback.*` — prefs "sound" (vol, vibro) і віброклац на Rotate/Tap/A; Settings -> Sound. Тест — `data/lua/sound.lua`.
  BT-колонка (`nilka::btaudio`, `NILKA_HAS_BTAUDIO`): S3 має лише BLE, тож через співпроцесор ESP32 з прошивкою
  `btbridge/` (окремий PlatformIO-проєкт: `pio run -d btbridge -t upload --upload-port COMx`; USB-C навиворіт —
  CH340 на співпроцесор). Заводська прошивка співпроцесора (`TAIJI_KNOB_32`, IDF 5.4) — A2DP *sink* + AVRCP (трек/
  обкладинка по UART) + BLE HID, колонку не вміє. btbridge: A2DP source через legacy PCM-колбек
  (`esp_a2dp_legacy_api.h`; новий API IDF 6 хоче закодований SBC), XSMT IO32 = 1, пошук лише COD audio, PIN 0000/SSP,
  адреса в NVS, автопідключення 8 с. Канал UART 3 Мбод (S3 TX38/RX48 <-> ESP32 IO18/IO23), кадри `A5 5A тип len16 дані сума`:
  'C' команда (scan/connect/disconnect/forget/tone/status), 'P' PCM, 'E' подія, 'G' кредит; міст тримає наперед ~6 КБ (~35 мс; решта затримки — SBC і буфер колонки). disconnect вимикає автопідключення (NVS "auto")
  і відхиляє вхідні від колонки до наступного connect. UART до мосту: TX 4 КБ, RX 1 КБ.
  Поки Streaming — мікшер audio шле на колонку (I2S вимкнено, темп — кредити), тишу не шле. Без btbridge `available()` false.
  sim: вигаданий міст (`sim/sim_btaudio.cpp`), PCM грає на колонки ПК. UI: Settings -> Devices -> Bluetooth
  (`rom/apps/bluetooth`, Lua `btaudio.*`; connect/disconnect/forget — root). На залізі НЕ перевірено.
- Мікрофон (`nilka::mic`, `mic.h`, 12.2026; `NILKA_HAS_MIC`, Knob: PDM CLK45 DATA46, лівий канал): I2S0 (PDM на прийом уміє лише він, тому динамік —
  I2S1), 16 кГц моно. Таск "mic" живе, поки є слухачі (`Listener`, `Recorder`): зріз постійної складової, підсилення (prefs "mic"/"gain", типово 26 дБ),
  кільце 4 с у PSRAM; перші 200 мс — викидаються. `level`, `spectrum` (FFT 512, лог. смуги), `record` — WAV таском "mic rec" (заголовок
  оновлюється раз на 10 с). Вимикач — prefs "mic"/"enabled" (root). Lua `mic.*` (`lua/miclua.cpp`), сервісу треба `mic=yes` (`Context::mic`, як screen).
  Червоний значок у статусбарі малює сам statusbar.cpp (`watchMic`, "sys:mic") — не віджет. sim — вигаданий голос (`sim/sim_mic.cpp`).
  Параметри -> Звук -> Мікрофон (`rom/apps/sound`). Перевірено на Knob. Пакет `recorder` (Диктофон, записи — ~/recordings). Не зроблено:
  `m:pitch()`, `mic.on_sound` (сплеск), шумомір, спектр-шпалери, голос -> Home Assistant.
- `nilka::uart` (`uart.h`) — порт для застосунків: ESP UART2 (UART1 — міст BT), піни за замовч. `NILKA_EXT_UART_RX/TX`
  (Лілка: P4=47 / P3=48, як у Keira); sim — вигаданий GPS ($GPGGA щосекунди біля Києва). `nilka::http` (`http.h`) — синхронний
  HTTP(S): ESP esp_http_client + esp_crt_bundle (редиректи вручну), sim WinHTTP; file — у файл (папки створює, невдалий видаляє).
  Lua (`lua/comm.cpp`): serial.* (`serial.supported` — є UART плати; Knob — ні), http.execute і http.request (у фоні: job:done/result/cancel;
  таск "http" 10 КБ, стек у PSRAM (файли — через проксі fs), черга по одному, живе поки є робота +15 с; keep-alive — одне збережене з'єднання на scheme://host;
  GET/HEAD — до 2 повторів, на старому з'єднанні відповіді чекає 3 с, далі 5 с (слабкий WiFi Knob); `http::closeIdle` наприкінці скрипта){url, method, body, file} як у Keira; console.print -> sys.log.
  Сумісність з Keira: абсолютні шляхи поза /flash і /sd — від кореня SD ("/gps" -> "/sd/gps"); `state` = nil, якщо файлу стану
  немає (скрипти пишуть `state = state or {...}`); шрифт print за замовч. 20 (10x20). GPS-трекер користувача (автор — він сам) —
  пакет tracker (-> /usr/apps/tracker; маніфест, @config tiles; приймач — пакет `gps`), state і кеш тайлів OSM — ~/appdata/usr/apps/tracker
  (TILES_DIR = fs.cache_dir()/tiles у modules/tracker.lua; без fs.cache_dir — як у Keira). require — імена файлів у нижньому регістрі (LittleFS).
  package.path: папка скрипта (runFile), /usr/lib, /rom/lua, ~/lib, cwd (системні — раніше за ті, куди пише не-root).
- Поворот екрана: `display.setRotation(0..3)` — апаратно (MADCTL; таблиці `NILKA_LCD_MADCTL_ROT`/`XOFF`/`YOFF` у boards/*.h),
  тач — `touchToLogical` у input; width/height міняються на 90/270. `ui::setRotation` (prefs "display"/"rot", читається в
  nilka::begin до display.begin), наживо: прямокутний на 90/270 — lv_display_set_resolution + refreshScreen +
  AppManager::relayout + statusbar::resize (меню — у відсотках; поворот робиться з налаштувань, тож у стеку лише меню). Settings → Display → Rotation. sim — поворот у drawBitmap.
- Внутрішня RAM (Лілка: старт 241 КБ, ui -77, WiFi -46): LVGL виділяє через `src/system/lvmem.cpp` (LV_STDLIB_CUSTOM ->
  os::reallocLarge, PSRAM) — з CLIB дрібні (<4 КБ) йшли у внутрішню, меню й полотно з'їдали все (на старті Lua лишалось 1-9 КБ,
  TLS падав abort). mbedTLS -> PSRAM (`mbedtls_platform_set_calloc_free` у http_esp). `os::startTask(..., psramStack)` —
  стек у PSRAM (WithCaps), лише для тасків без запису у flash ("lua push"). Лог старту `[mem]` (main.cpp), Lua start/end — RAM/PSRAM. Стеки в PSRAM: input, audio (мікшер), buzzer, "lua push"; btlink — ні (пише NVS). loopTask Arduino видаляється в loop().
  Після WiFi: Лілка 149 КБ (було 109).
  Діагностика: shell `free` (total/free/min/найбільший блок), `ps` (таски: стек/використано/запас, RAM чи PSRAM; розміри —
  з os::startTask або sdkconfig). Knob після WiFi (12.2026): вільно ~136 КБ, блок 86 КБ; lvgl 16К (викор. 8.6К), esp_timer 8К
  (викор. 0.5К), network/btlink 4К (викор. ~2.3К) — урізати наші стеки нема куди (~2 КБ).
  Flash-проксі: LittleFS змонтовано в "/lfs", на "/flash" — свій VFS (filesystem_esp.cpp, esp_vfs_t з CONTEXT_PTR, ctx не NULL),
  кожна операція — `os::runInternal` (стек поточного таску в PSRAM -> виконати таском "flashio", 4 КБ внутр. (використано ~2.6), prio 3; інакше напряму).
  Так само prefs (NVS), wifi::setEnabled/connect/disconnect/setTxPower (esp_wifi_init читає NVS), fs::info flash, ESP.getFlashChipSize.
  Тому стеки в PSRAM: telnet, console, lua (luarunner), autorun, wallpaper-Lua, ftp. НЕ в PSRAM: web (OTA пише flash напряму), lvgl,
  network, btlink. Новий код, що звертається до flash повз fs/prefs/wifi, з таску зі стеком у PSRAM — обгорнути в os::runInternal.
  Перевірено на Knob: shell/Lua/FTP над /flash, prefs, wifi off/on, HTTPS у файл, полотно; вільно ~105 КБ (було ~63 з консоллю).
  Резерви на потім (якщо знову впремося в RAM; 12.2026 вільно 112 КБ у спокої, ~103 з telnet):
  (а) стек LVGL 16 -> 12 КБ (використано ~8.4 з -O2) — +4 КБ, просто. У PSRAM — ризиковано: таск викликає esp_lcd/SPI,
      ISR передачі під час запису у flash (кеш вимкнено) не дістане до PSRAM; не пробували.
  (б) своє ядро (`custom_sdkconfig`): ESP_TIMER_TASK_STACK_SIZE 8 -> 4 КБ (використано ~0.5), CONFIG_NVS_ALLOCATE_CACHE_IN_SPIRAM=y, буфери WiFi
      (ESP_WIFI_*_BUFFER_NUM, MGMT_SBUF), стеки sys_evt/ipc — разом ~5-10 КБ. НЕ зроблено (12.2026): pioarduino перезбирає бібліотеки IDF у СПІЛЬНІЙ ~/.platformio/packages, і проєкт без
      custom_sdkconfig (extbridge) перевстановлює їх назад — збірки б'ються (~11 хв щоразу). Лише з окремим `packages_dir` для nilka. IDLE1 — запас лише ~128 Б (CONFIG_FREERTOS_IDLE_TASK_STACKSIZE). Зараз ядро: TRY_ALLOCATE_WIFI_LWIP=y,
      FATFS_ALLOC_PREFER_EXTRAM=y, SPIRAM_MALLOC_ALWAYSINTERNAL=4096 (під час роботи — 64, main.cpp), WiFi useStaticBuffers(false).
  (б2) там само — менше коду в IRAM (у S3 IRAM і DRAM з одного SRAM): CONFIG_ESP_WIFI_IRAM_OPT=n, ESP_WIFI_RX_IRAM_OPT=n,
      LWIP_IRAM_OPTIMIZATION=n — десятки КБ купи, ціна — пропускна здатність WiFi.
  (в) рендер LVGL у PSRAM + малі DMA-буфери передачі (~20 КБ на Knob, повільніші анімації).
  (г) таск "audio feed" (12 КБ внутр., лише поки грає) — стек у PSRAM: декодування MP3 повільніше (перевірити на хрипи).
- Меню: значення пункту — після '\t' ("FPS\ton"): окрема мітка праворуч (без двокрапки, як у Keira); на круглому такий пункт — рядок на 78% ширини, шрифт 20 (без значення — 28).
  `Menu::remove(i)`. Режими статусбару по колу off -> value -> icon.
  `Menu::addSeparator()` / `MenuApp::separator()` — риска, займає індекс як пункт, але вибір її перескакує (selectAt з dir).
  Заголовок — `ui::Title` (`widgets/title.*`): круглий — літери `lv_draw_letter` з rotation по дузі R-46 угорі (у DRAW_MAIN
  невидимого об'єкта на весь екран; задовгий — "..." за MAX_SPAN 110°), прямокутний — смужка (font 20, риска primary знизу).
  Повзунки — `Menu::addSlider(icon, text, SliderSpec{min,max,step,value,unit}, onChange)` / `MenuApp::slider` / Lua `m:slider`:
  круглий — activate вмикає правку (`editIdx`): Rotate/стрілки — значення, lv_arc `gauge` 135..45 (ADV_HITTEST — інакше тап
  усередині кола крутив шкалу), решта пунктів text_opa/4, тап/A/Back — кінець; прямокутний — lv_slider окремим рядком під назвою і значенням (←→ на
  вибраному — значення, A — правка з ↑↓). Lua: подія "change" (у черзі лише остання на пункт), `set_slider`.
- Меню застосунку (сторінка пакета, довгий тап на робочому столі, Files -> .lua): дії — Налаштування, Скинути стан, Стерти дані, (Оновити),
  Видалити/Прибрати; --- ; «Деталі» (appconfig.details; пакет — свої: версія, Needs, Depends, Needed by): Опис —
  `TextViewerApp::fromText`, версія, автор, вимоги, папки застосунку й даних (тап -> Files).
- `services/ftp` — FTP-сервер (порт 21, один клієнт, лише пасивний PASV/EPSV; LIST/NLST/MLSD, RETR+REST, STOR/APPE, DELE,
  MKD/RMD, RNFR/RNTO, SIZE), корінь "/" — flash і sd; prefs "ftp"/enabled; USER/PASS — користувач ОС, після входу таск
  FTP бере його uid (права на файли), кінець сеансу — знову root. Таск 8 КБ (внутрішня —
  пише у flash), буфер 8 КБ у PSRAM. `net::localPort/localIp` — для PASV. Файли — `fs::open` (у sim — UTF-8 імена через _wfopen).
  UI: `rom/apps/servers` (Lua; тап — увімк/вимк, нижче спільні IP і mDNS). Перевірено ftplib у sim.
- Shell-скрипти: `sh FILE [ARG]` (підоболонка — cd не виходить назовні), `. FILE` / `source`; `x.sh`, `./x.sh`, `x.lua` —
  запуск напряму. Коментарі #, #!, `$0..$9 $# $@`, `\$`; exit завершує лише скрипт; ^C перериває; вкладеність до 8.
- Мови UI (`system/i18n.*`): `ui::tr("English")` — gettext-подібно, таблиця UK у i18n.cpp (нема — англійський рядок);
  `trPair(name, value)` для "назва\tзначення". prefs "ui"/"lang". Settings -> System -> Language: вибір -> `AppManager::rebuild({...})`
  (заміна всього стеку без анімації; showNow — lv_screen_load, бо screen_load_anim перемикає із затримкою).
- `lib/nilka/src/usb_stubs_esp.inc` — порожні драйвери класів TinyUSB (audio, video, hid, midi, net, vendor, dfu) і host: таблиця
  в usbd.c тягнула всі разом зі статичними буферами. Об'єкта `USB` Arduino немає (його конструктор створював таск при старті) —
  usbdrive кличе `tinyusb_init` сам. Knob (12.2026): старт 240 -> 268 КБ, у спокої 85 -> ~115 КБ, блок 44 -> ~70 КБ.
- `nilka::usbdrive` — SD як USB-флешка (TinyUSB MSC через USBMSC Arduino поверх `fs::sdRawOpen/sdRead/sdWrite`), Files -> SD card (довгий тап / Start — властивості) -> USB drive
  (`apps/usbdrive`): COM-порт зникає, вихід — Back або «витягти» на ПК -> перезапуск. Лілка — працює; Knob — не перевірено.
- Пам'ять: telnet-таск (24 КБ) живе лише коли telnet увімкнено, "audio feed" (12 КБ) — лише поки є потоки (+3 с).
  Гучність (feedback) зберігається в NVS із затримкою 1 с — запис на кожен клац енкодера рвав звук. Статусбар: пам'ять — «RAM / PSRAM» в одному віджеті (за замовч. mem = value, PSRAM off); Bluetooth (синій — колонка).
- TextInput — fullscreen (статусбар закривав символи), без жестів енкодера (`spinGestures` false). На прямокутному — flex-колонка на screen(): content() виключено з розкладки
  (IGNORE_LAYOUT|HIDDEN), інакше він виштовхував клавіатуру за екран.
- Зображення: `system/imagecodec.*` — `ui::image::decode(data, n, Sink)` BMP/PNG/JPEG блоками RGBA (Sink::begin/block), `size()`,
  `readFile()`. PNG/JPEG — lodepng і TJpgDec зі складу LVGL (`LV_USE_LODEPNG/TJPGD` у lv_conf, викликаються напряму):
  lodepng LVGL повертає `lv_draw_buf_t*` (байти RGBA, stride), TJpgDec LVGL віддає BGR; progressive JPEG — ні; PNG до ~3 Мп.
  Lua `image.load` і MadPlayer.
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
- `ui::MenuApp` (`system/menuapp.*`) — застосунок-меню: title + add(icon, text, cb) до відкриття, «назад» автоматично;
  пункти без cb — рядки інформації. `opener<T>()` — колбек «відкрити T». Версія ОС — `system/version.h`.
- `nilka::sys::info()` (`sysinfo.h`) — причина скидання (`resetReason()`, у лозі старту і About → Board), чип, ядра/МГц, flash/PSRAM, вільна RAM, MAC; `NILKA_BOARD_TITLE` у boards/*.h.
- Корінь стеку — робочий стіл (`apps/desktop`, 12.2026; окремого лаунчера немає): одним списком картки-віджети, ярлики і завжди Файли, Термінал,
  Параметри, Віджети. Усе, крім вбудованого, — файли в `~/desktop` і спільному `/home/public/desktop`; ярлик на `.../share/widgets/NAME.lua` — віджет.
  Порядок — `~/desktop/.order` (ціль[ аргументи] або `files|terminal|settings|widgets`). Зміни бачить через `users::desktopSerial()`.
- Жест «налаштування» -> швидка панель (`rom/apps/quick`: яскравість, гучність, WiFi, колонка, «Не гасити» (`screensaver.keep_on`), тема) -> «Усі
  параметри» (`rom/apps/settings/settings.lua`; `apps/settings` — лише `launchSettings()`). Розділи — за наміром: Зв'язок (WiFi, Bluetooth,
  Сервери), Вигляд (тема, шпалери, статусбар, заставка), Екран і звук (яскравість, гасити екран, звук), Керування (поворот, жести кільця,
  вібрація, клавіатура), Застосунки (пакети), Пристрій (мова, дата й час, користувачі, ім'я, сховище, USB-флешка, копія, про пристрій),
  Розробнику (сервіси, розширення, журнал, звіт про збій, скидання). Шляхи «Settings -> …» нижче в цьому файлі — подекуди старі.
  Назви пунктів — короткі, щоб на круглому не прокручувались (пункт ≤ ~210 px шрифтом 28, «назва\tзначення» разом ≤ ~185 px
  шрифтом 20; перевірка — ширини Montserrat-Medium через PIL і кадри симулятора обома мовами); довге (час+дата, ввід) — окремими рядками.
- Застосунки: `apps/filemanager` (корінь Flash/SD, кожна папка — окремий App у стеку; деталі: розмір/перейменувати/
  видалити; «New folder»), `rom/apps/wifi` (вкл/викл, скан у фоні, підключення, деталі/забути — довгий тап / Start), 
  Шрифти Montserrat 14/20/28/48 — свої (`src/system/fonts`, `tools/gen_fonts.sh`, lv_font_conv): латиниця, Latin-1, кирилиця
  з Ґґ, «»—№€ і символи LVGL; ті самі імена lv_font_montserrat_N, вбудовані вимкнено в lv_conf (LV_FONT_CUSTOM_DECLARE).
  lv_font_conv 1.5 пише LV_VERSION_CHECK(8,0,0) і cache — скрипт виправляє під LVGL 9; без стиснення.
- `tools/opt_flags.py` — middleware: Lua і LVGL (будь-який *.c у шляху з `/lua/` або `/lvgl/`; копії бібліотек у
  .pio/build/<env>/libXXX/) з `-O2 -fjump-tables -ftree-switch-conversion` (ядро — `-Os -fno-jump-tables`, switch у luaV_execute
  ставав ланцюжком порівнянь). Lua разом з одноразовим хуком: цикл 300k з 208 до 118 мс, 100k викликів з 245 до ~100 мс.
  LVGL: прокрутка каруселі -17..19% (+10 КБ прошивки). З -O2 кадри стека LVGL більші: startOs (робочий стіл, знімки статусбару)
  у loopTask переповнював 8 КБ -> зіпсована купа, interrupt wdt на замку купи — `SET_LOOP_TASK_STACK_SIZE(16 КБ)` у main.cpp
  (loopTask видаляється після старту). `heap_caps_malloc_extmem_enable(64)` на початку setup(): malloc від 64 Б — спершу
  PSRAM (ядро — від 4 КБ). Поріг 512 -> 64 (12.2026): Knob у спокої з консоллю й «Тривогою» 68 -> 95 КБ; швидкість Lua (A/B на Knob) — у межах шуму.
  Статичні буфери — НЕ `static T buf[N]` (лежить у внутрішній .bss назавжди), а `static T* const buf = os::permanentLarge<T>(N)`
  (PSRAM, ліниво) або вектор на час роботи; таблиці — constexpr (rodata). Так перенесено звук (мікшер, feed, MOD, MIDI,
  осцилограф), буфер OTA у web, CRC32: .bss 122 -> 94 КБ. Разом (12.2026, Knob): у спокої з консоллю 112 КБ вільно, блок 68 КБ;
  telnet-сеанс -9 КБ (з'єднання ~3, вхід ~6.5 — дрібні рядки історії/оболонки; після закриття повертається) -> ~103 КБ.
  Перевірка статичних: nm -S --size-sort firmware.elf, адреси 0x3FC88000..0x3FD00000. Таск lvgl з -O2: використано ~8.4 з 16 КБ. Так само всі таски, що рендерять LVGL
  поза таском lvgl (знімки, накладка шпалер): GIF-шпалери 6 -> 16 КБ (переповнювався), "lua push" 10 -> 16, video 10 -> 14, screenshot 6 -> 16 (PSRAM; Select+Start на Лілці падав).
- Заміри UI на залізі без рук: Lua `ui.inject` (події в чергу `nilka::input.inject`) + `ui.render_stats` (RENDER_START..READY
  дисплея LVGL). Прокрутка каруселі робочого столу, мс/кадр (Knob, 12.2026): без шпалер 53 (-Os) -> 43 (-O2); колір/картинка 96 -> 80
  (-O2) -> 57 колір / 69 JPEG (окремі підкладки, див. Menu); без масштабу пунктів було б ~24 — решта — transform_scale (ARGB-шар
  і попіксельне перетворення кожного пункту).
- Продуктивність Lua-графіки (Knob): примітиви прямі (лінія ~28 мкс, rect/pixel ~5-9 мкс); `canvas()` не бере ui::Lock
  (`closed` атомарний — LVGL тримає Lock на весь рендер). pushCopy копіює шматки на всю ширину `os::dmaCopy` (async memcpy
  GDMA + cache msync; sim — false -> memcpy). waitPending чекає `os::Signal` з колбека DMA (не sleepMs(1): шматок ~0.6 мс,
  сон 1-2 мс — повний кадр був ~40 мс, став ~20). Круглий статусбар: віджети живуть на невидимому екрані `srcScr`, на
  root — `lv_image` з готовою повернутою картинкою (lv_snapshot без повороту + свій білінійний поворот у цілих 16.16; перезйомка
  лише віджета, що змінився — `changed(o)` кладе його в `dirty`; setLabel/setShown/кольори/смужки порівнюють старе значення;
  зсув по дузі до 1.5° — лише переносить картинку). Схований статусбар (fullscreen) не перезнімає. Поки йдуть кадри pushFrame з
  накладкою (`ui::overlayStreaming()`), relayout робиться з `lv_display_enable_invalidation(false)` + lv_obj_update_layout(root)
  (інакше LVGL ~35-50 мс перемальовував полотно з PSRAM під статусбаром щосекунди — «підвисання»), а pushFrame сам передає
  смугу старої+нової рамки накладки (`ovBox`). Знімок віджета під навантаженням ~2-5 мс, поворот ~3-5 мс. pushFrame на круглому не ріже кадр навколо
  віджетів і не кличе lv_refr_now: `statusbar::pieces()` -> відрізки ARGB (ovRuns), pushCopy змішує їх у шматок сам.
  (lv_snapshot кореня з ARGB-картинками на прозорий шар у LVGL 9.3 змішує кольори неправильно — тому pieces.)
  wallpaper.lua напряму: 11.7 -> ~22.5 к/с (fullscreen ~24; межа — draw: повне стирання + PSRAM). Під telnet Lua (таск без
  прив'язки до ядра) може ділити ядро 1 з передачею. Шпалери Lua: render інвалідовує лише змінене (чорнило кадру +
  показаного, `Context::wallpaper(buf, area)`, хук викликається БЕЗ Lock). Поки звичайний екран нерухомий — `ui::pushWallpaper`:
  кадр шпалер напряму (pushFrameImpl, withScreen) + накладка екрана (меню): `buildScreenOverlay` малює екран у ARGB8888 сам
  (`renderArea`: lv_layer + lv_obj_redraw, як lv_snapshot, але лише область `scrDirty` — що змінилось; решта рядків — зі старого
  знімка; один прохід на прозоре — для меню збігається зі знімками на чорному/білому тлі до ±3) -> колір × альфа -> scrRuns по
  рядках (scrRowStart), `blendScreen` у pushCopy перед статусбаром. Змінився екран — подія LV_EVENT_INVALIDATE_AREA
  дисплея (крім `ui::OwnInvalidation` — кадр шпалер, finish_layer прихованого canvas, домальовування під віджетами; крім смужки
  статусбару на прямокутному; крім проби LVGL get_max_row — область x1=x2=y1=0 у КОЖНОМУ рендері) -> назад до LVGL, поки
  не постоїть 100 мс; повна перезйомка ~140 мс. Зорі під меню: 5.2 -> ~22 к/с. Під Lua/GIF-шпалерами анімації є, але поки
  крутиться карусель (`Menu::animating()` — лічильник анімацій, deleted_cb) або йде перехід екранів (prev_scr/scr_to_load дисплея),
  luaFrame кадр не бере (скрипт/GIF чекає): інакше кожен кадр шпалер — повне складання екрана LVGL, 2 кадри на анімацію замість 4
  (~90-100 мс/кадр; раніше анімації під ними вимикали зовсім). Повідомлення (notify) над прямими кадрами (pushFrame і pushWallpaper): знімок пігулки (`notifyPill(serial)`)
  змішується в pushCopy там, де вона зараз; рух/поява/зникнення — у `ui::QuietOverlayChange` (поки йдуть прямі кадри — без
  інвалідації, смугу «було/стало» передає наступний кадр; припинились — `stopStreaming` інвалідує, де пігулку малювали ми).
- Watchdog idle-таску ядра 0 — 30 с (main.cpp): 5 с спрацьовували, коли кілька тасків разом (шпалери + сервіс + встановлення пакета) забирали
  ядро. Віджети статусбару: fill_rect без заокруглення (і напівпрозорий) — напряму в буфер, решта — через ui::Lock (кожен виклик чекає рендер).
- `tools/asm_flags.py` — middleware, що виключає ARM-асемблер LVGL (`lvgl/**/*.S`, neon/helium) зі збірки:
  на Xtensa він не потрібен, а асемблер падає на typedef із C-заголовків.

- Модуль розширення (`extbridge/`, окремий PlatformIO-проєкт, envs `c3_generic` (SuperMini, усі піни) і `s3_m5` (S3-Zero: лише Cap + Grove, GPIO 1-13; hardware/s3-cap-module), плати — `extbridge/src/boards/`; протокол — docs/ext-protocol.md): GPIO/ШІМ/АЦП/I2C/UART
  для Knob (пінів назовні немає) і будь-якого хоста, як у Klipper — модуль виконавець з годинником мкс, `M_AT` — команда в момент,
  стеження за пінами/АЦП-потік — на модулі. Спільний код без залежностей — `lib/nilkaext` (extproto.h — повідомлення, Writer/Reader,
  Deframer A5 5A+CRC16; extlink — go-back-N, вікно 8, RTO 40..640 мс; extcrypto — X25519+SHA256 через PSA, бо IDF 6/mbedtls 4
  ховає mbedtls_ecdh). extbridge підключає її `lib_deps = symlink://../lib/nilkaext`. Транспорти модуля: ESP-NOW (шифрований LMK
  після сполучення: BOOT 2 с -> S/O -> шифрований H) і USB CDC (кадри A5 5A, інші байти — консоль). Хост мовчить 2 с — піни
  у безпечний стан. Модуль без хоста 3 с перебирає канали 1-13 за маяком B. Перевірка з ПК — `extbridge/tools/exttool.py COMx`.
  C3 SuperMini користувача — COM7 (USB-JTAG). Відкривати порт з dtr=rts=False: зміна DTR/RTS скидає C3 і може лишити
  в завантажувачі (тоді `esptool --before no_reset --after watchdog_reset chip_id`). По USB на залізі перевірено (exttool).
  Knob <-> C3 по ESP-NOW на залізі працює (12.2026): сполучення, RTT ~3.5 мс, GPIO/АЦП/blink, перезапуск модуля -> replay.
  Час у циклах — лише знакова різниця (int32_t(now - t)): мітку часто ставлять пізніше за `now` проходу (це ламало сполучення).
  Тест Link на ПК (втрати 0-50%) — проходив. Зібрано c3+s3; на залізі НЕ перевірено.
  Виконавець повідомлень — `extp::Executor` (lib/nilkaext/extexec, лише Arduino): спільний для extbridge і власних пінів Лілки.
  Хост: `nilka::ext` (ext.h/ext.cpp спільне; ext_esp.cpp — ESP-NOW + Executor на `NILKA_EXT_PINS` (Лілка P3-P8: 48 47 21 14 13 12,
  Wire1 / Serial2 — той самий UART2, що nilka::uart); sim/sim_ext.cpp — вигаданий модуль з власним Link). Таск "ext" (6 КБ PSRAM,
  core 0, prio 4) під Guard: маяк B 200 мс, H 300 мс, CLOCK 500 мс (зсув — мін. RTT з 8 вибірок), тиша 3 с — новий сеанс.
  Радіокадри дорогі (wifi + ext на ядрі 0): UART модуль збирає до паузи 5 мс / 60 мс, ack — до 10 мс або 4 кадри, таск спить `Link::waitMs`
  (GPS 9600 до цього — ~120 кадрів/с, ~35% ядра 0).
  Запити з тегом -> Waiter + os::Signal (0.6 с; ERROR з тим самим pin/bus будить одразу). Журнал налаштувань (map id<<8|pin) —
  replay після W+словника. `wifi::holdRadio` — лічильник: STA без сну навіть із вимкненим WiFi. Сполучення автоматичне (перший O).
  Shell `ext` (cmd_ext.cpp, EXT_COMMANDS), Settings -> Пристрої -> Розширення (`rom/apps/extension`). Перевірено в sim (telnet): pair, info, GPIO,
  перемичка, АЦП, I2C scan/xfer, UART, watch/stream/events, blink (крок 100 мс), off/on -> replay.
  Плата й модуль — одночасно (12.2026, перемикача source немає): пін — GPIO модуля або GPIO | `ext::LOCAL`, для людей — назви `P3` / `EXT 4`
  (`pinByName/pinName`); `ext::pins(need)` — дозволені піни (модуль надсилає свої — extbridge/src/board.h; останній словник — prefs "ext"/"dict"),
  з позначкою, чим зайняті. Шину/порт обирає ОС: `i2cOpen(sda, scl)`, `uartOpen(rx, tx, baud)` -> номер; Lua закриває їх з кінцем скрипта
  (власник — останній, `ext.keep_open()`). @config тип `pin` (`need=in,out,adc,pwm`) — вибір в appconfig.lua. Лілка: ext — UART1, Lua serial — UART2.
  Lua `ext.*` (lua/extlua.cpp; приклад data/lua/c3led.lua). Світлодіод C3 (GPIO8) — пін "LED": поки є хост — його, інакше стан.
  Тест UART — data/lua/extuart.lua; консоль модуля `spy` (за замовч. on) друкує UART_WRITE/UART_DATA. Модуль бере канал
  з маяка B хоста (сидів на сусідньому каналі — чув із втратами ~30%).
  Статусбар: віджет extension (значок shuffle праворуч перед WiFi; зелений/сірий/синій) — лише коли джерело — модуль.
- Яскравість: `ui::brightness/setBrightness(p, save)` (prefs "display"/"bright", 5..100, застосовується з першим кадром замість 100),
  `brightnessSupported()` = `NILKA_LCD_BL >= 0` (Лілка — ні); Settings -> Display -> Brightness і Sound -> Volume — повзунки
  меню (`m:slider`; яскравість — set_brightness(v, false) наживо, зберігається раз на секунду в on_tick і при виході).
- Headless — плата без `NILKA_HAS_DISPLAY` (і лише це; інші NILKA_HAS_* — як у будь-якої плати; config.h: чого плата
  не задала — 0). Env `headless` (`boards/headless.h`, голий ESP32-S3 N16R8): build_src_filter виключає apps/, widgets/, dialogs/,
  ui/appmanager/menuapp/statusbar/notify/wallpaper/splash/icons/screenshot/jpegframe/fonts, lua/display.cpp; заглушки —
  `src/system/headless.cpp` (ui::lock/post/notify -> лог/screenshot/brightness, Lua display/image/controller — помилка
  «no screen on this device»); modules.cpp — ui-діалоги й statusbar під `#if NILKA_HAS_DISPLAY` (ui.notify/alert -> термінал).
  LVGL лишається бібліотекою (lodepng/inflate для pkg). Прошивка 2.1 МБ. Lua controller на headless-платі з кнопками
  поки не працює (живе в display.cpp). На залізі НЕ перевірено.
- Документація для людей (12.2026, для новачка; мова — «Параметри → Екран», без внутрішніх термінів): `README.md` (що це, карта документів), `docs/start.md` (перші
  кроки), `guide.md` (інтерфейс), `extension.md` (піни, модуль), `build.md` (збірка, симулятор), `development.md` (архітектура), `hardware.md`, `docs/shell/*.md` і `docs/lua/*.md` (за темами;
  `lua/first-app.md` — навчальний приклад), `ext-protocol.md`, `credits.md`, знімки — `docs/img` (симулятор), `LICENSE` (GPL-3.0-or-later).
  ПІДТРИМУВАТИ: нова Lua-функція/команда/плата/бібліотека — одразу правити відповідний docs/*.md. Сторінка: для чого -> приклад -> довідник.
  `man` читає shell/ і lua/ з /rom/share/doc: команда — рядок таблиці, перша комірка якого починається з `` `назва ``; тема — заголовок `##`.
- Версія: `tools/build_number.py` (pre-script) при справжній збірці (не при індексації IDE) збільшує `tools/build_number.txt`
  і пише `src/system/build_info.h` (у .gitignore) -> `nilkaVersion()` = "РРРР.ММ.ДД.N" (`system/version.cpp`), `nilkaCompiler()`.
  About -> Program, `uname`, банер оболонки, `sys.version()`.
- Задачі термінала (Terminal): кожна команда — таск "cmd" (24 КБ PSRAM, jobTask) зі своєю `shared_ptr<Shell>`; таск сеансу
  лише читає байти: key() під час команди кладе їх у JobInput (ввід задачі через Shell::setInput), ^Z (0x1a) — `SIG_STOP` у
  sig задачі (Shell::waitStopped у interrupted/readByte — Lua стоїть у хуку) + термінал бере `cloneShell()` (cwd, env, functions).
  fg/bg — Terminal::jobControl (лише цілим рядком; команди fg/bg у таблиці — заглушки для скриптів), `cmd &` у кінці
  рядка — задача з виводом у термінал; номер задачі — найменший вільний, передній план отримує його лише на ^Z.
  `jobs` — гачок `Shell::listJobs` (Table під м'ютексом, бо кличе таск задачі). Вивід — `TermOut` (shared — Job::out тримає його, поки задача жива; detach при
  закритті сеансу); ~Terminal: задачам SIG_INT + io->gone (як SIGHUP). Транспорт кличе `poll()` кожні 20 мс (кінець
  задачі, «[1] Done», redraw після wall); тайм-аут бездіяльності не рахується, поки `busy()`. Набране наперед і не прочитане командою
  (`Shell::takeInput` + JobInput::buf) після її кінця подається в key() знову (як буфер tty; з ^C — відкидається). MAX_LINE 1024. `nohup` — jobs::start (dmesg).
  Реєстр сеансів (після входу): `Terminal::sessions()` (who), `Terminal::wall()`. telnet: слухач "telnetd" (4 КБ PSRAM) +
  таск "telnet" на сеанс (24 КБ PSRAM), до 3 сеансів (`peers`). Перевірено в sim і на Knob (12.2026; RAM у спокої ~87 КБ).
- Розмір вікна: telnet просить NAWS (IAC DO 31), SB -> `Terminal::resize` -> $COLUMNS/$LINES оболонки (поки команда
  йде — після неї), команді — у ввід `ESC [ 8 ; рядки ; стовпці t` -> Lua `term.getkey()` "resize" (оновлює ctx env), `term.size()`
  бере env без запиту ESC[6n. lc 1.5 перераховує розкладку.
- `shell::Terminal` (`system/shell/terminal.*`) — спільний редактор рядка (логін, історія, курсор по символах UTF-8, вставка в
  середину, Home/End/Del, ^A^E^U^K^W^L, Tab — команди й шляхи; CSI і SS3 стрілки) для telnet і
  COM-консолі; транспорт лише подає байти в `key()`. telnet лишає собі тільки IAC і тайм-аут.
  `services/serialconsole` — таск "console watch" (2 КБ PSRAM) чекає байт у Serial (`os::consoleAvailable/Read/Write`) і запускає
  "console" (24 КБ) з Terminal без пароля; 15 хв — закривається. Команди: uname -a/-s/-n/-r/-v/-m, lscpu, lshw, neofetch,
  usbdrive (відкриває UsbDriveApp через ui::post).
- Статусбар: під кожним віджетом на круглому — напівпрозора пігулка (`backdrop()`); PSRAM — окремий віджет psram.
- Menu: перенесення `startMove(i, onMove, onEnd)` (Lua `m:move`, події "move"/"move_end"): пункт кольором secondary теми
  (підкладка або текст — за темою), Next/Prev міняють місцями з сусідом, тап / A / Back — кінець; тап-жест лише
  ковтається — кінець робить LVGL-клік (інакше той самий тап відкривав пункт).
- Lua display: `fill_rect/rect(..., radius, opa)`, `arc(..., width, opa, rounded)`, `text_arc(str, cx, cy, r, angle, color, size)` —
  літери через `lv_draw_letter` з rotation (піввисоти великої літери — зсув базової лінії, щоб рядок був по центру r).

- Bind-монтування (`fs::bind/unbind/mounts/roots/isMountPoint/readOnly`, filesystem.cpp): будь-яка папка/файл з /flash чи /sd ->
  будь-який шлях, опційно ro (fs::open з w/a/+, remove, mkdir, rename відмовляють; Lua io.open — ні, бо native()). Таблиця —
  `/etc/fstab` ("SRC DST none bind[,ro]"); `/etc` — вбудований bind на `/sd/etc` (без картки `/flash/etc`, таблиця перечитується
  при зміні стану SD). `real()` — найглибша ціль; `list()` додає цілі, що лежать у
  папці (`addMountPoints`); корені (`fs::roots()`: home, sd, flash, потім цілі в корені — etc, mnt...) — у shell ls, Files, pickFile,
  FTP. `/home` (`fs::HOME`) є завжди (за замовч. `/sd/home`, без картки `/flash/home`), `setHome` = bind. Shell `mount [-r|-o bind,ro] SRC DST`, `umount DST`.
- `/tmp` (`fs::TMP`) — вбудований bind, як /etc: `/sd/tmp` (без картки `/flash/tmp`); кожен том очищується при першому
  зверненні після старту (`prepareTmp` у ensureLoaded). Lua `os.tmpname()`; Lua resolve лишає як є шляхи під `fs::roots()`.
- Маніфест Lua (`system/lua/manifest.*`, без Lua): коментарі `-- @name/@desc/@author/@version/@icon/@config` на початку
  скрипта; `@config KEY TYPE "Назва" default= help= options= min= max= step= unit= maxlen=` (text password bool select
  number color pin; `select from=файл.lua` — варіанти з файлу даних, до двох рівнів, читає appconfig.lua). Значення — `luart::dataPath(script, ".config")` = ~/appdata/<шлях без розширення>/config (key=value; state —
  `.../state`; `luart::appDir` — застосунок-папка "x/x.lua" -> ".../x"; ~ — `users::dataHome()` (root -> nilka; `appDir(script, create, homeDir)` — чужа, для purge); без /home — /flash/appdata/<ім'я>; `data/` — `fs.data_dir()`),
  у Lua — глобальна `config` (`setConfig` у runFile), `ui.config()` -> `rom/lua/appconfig.lua` (поля через sys.manifest().fields,
  sys.app_config/set_app_config; довгий тап — help, «Скинути все»; потім `ui._reload_config` перечитує config). C++ (Files, робочий
  стіл) — `LuaRunnerApp::appInfo(what, script)` -> `rom/apps/appinfo` (settings/details/reset/clear); `luart::iconFor`. Діалог числа — `system/dialogs/numberinput.*` (`ui::pickNumber`).
  Іконка: `Menu::add(icon)` — символ або шлях картинки (починається з '/'): `system/icons.*` `ui::iconImage(path, size)` —
  зменшена під висоту шрифту пункту ARGB8888, кеш (ключ — шлях+розмір+розмір файлу); сусіди каруселі — image_opa.
  `MenuApp` копіює рядок іконки. Files і файлпікер — ім'я файлу і значок типу (`FileManagerApp::typeIcon`); деталі .lua —
  aboutRows + «Налаштування». Робочий стіл (запускач) — назва з @name та @icon (`iconOf`), довгий тап по .lua — MenuApp
  (про застосунок, Налаштування, Прибрати).
- Лог: `nilka::syslog` (lib, спільний): os::log (і ESP_LOGx через esp_log_set_vprintf) -> кільце 32 КБ PSRAM з часом
  "[  12.345] " + хвіст 3 КБ у RTC_NOINIT (переживає panic/reboot -> `previousBoot()`), `crashReport()` — coredump з flash
  (розділ coredump є в default_16MB, ядро пише ELF; summary + panic reason), `eraseCrash()`. Після старту (кінець startOs, лише ESP) `syslog::setConsole(false)` —
  os::log і ESP_LOGx більше не йдуть у Serial (shell `dmesg -E/-D`, `dmesg -w` — стежити). `/var` — вбудований bind як /tmp,
  не очищується. `services/syslogd` (таск PSRAM-стек; coredump — os::runInternal): старт після падіння / є coredump ->
  /var/log/crash.log + notify; кільце -> /var/log/messages раз на 5 с (flash — 30 с), ротація 256 КБ. Shell `dmesg [-c] [-p]`.
- Shell: `env` (HOME PATH USER SHELL; PWD = cwd), `$NAME`/`${NAME}` (expand до split; не в '...'), `NAME=V`, export/unset/
  env/which; не вбудована команда — `Shell::which` по PATH (`Shell::defaultPath` = /usr/bin:/rom/bin:$HOME/bin — свої останні; become/sudo/su ставлять PATH заново;
  NAME, NAME.sh, NAME.lua); `sh` відновлює env; Terminal: `profile()` (/etc/profile, $HOME/.profile, $HOME/.shrc) після входу; Tab — і команди з PATH.
  Зручності (cmd_shell.cpp, SHELL_COMMANDS): alias/unalias (`applyAliases` у runSimple — перше слово, `\NAME` — без), `~`/`~user` і
  `$RANDOM` в expand, `cd -` (OLDPWD), pushd/popd/dirs (`Shell::dirStack`), set -e/-x/-u (`errexit` — у runList, крім
  `condDepth` умов і лівої частини && ||, лише в скриптах; `xtrace` — після globArgs; `nounset` — `unbound` у expand),
  trap EXIT/INT (`Shell::traps`, runScript для sh-підоболонки; EXIT — і кінець сеансу в exec), local (`Shell::locals` — кадр
  на runFunction, відновлення на виході), type, command [-v], expr. `split(..., wild, quoted)` — слово з лапок/`\` не
  перенаправлення (`\>`). Terminal: `!! !$ !N !-N !prefix` (expandHistory у submit; !N — з $HISTFILE), ^R (searching),
  PS1 (Shell::prompt: \u \h \w \W \$ \n \e; типово `\u@\h:\w\$ `).
- Дії ОС: `Action::Home` (BottomToTop / C) — `AppManager::home()` (проміжні мовчки, верхній з анімацією), `Action::Settings`
  (RightToLeft / D) — `openSettings()` (`setSettings(launchSettings)` у main — Lua-застосунок, корінь позначає себе
  `AppManager::markSettings` (Lua `m.settings = true`); уже є в стеку — закрити все над ним).
  Спершу подію бачить застосунок (програвачі гортають RightToLeft); полотно Lua пропускає Home/Settings без capture_back,
  але кнопки C/D завжди лишає собі (ігри/трекер ними керують); Select+C / Select+D — Home/Settings звідусіль (ui.cpp, до dispatch).
  Lua serial: порт один, закриває лише скрипт, що відкрив його останнім (номер у реєстрі) — інакше Settings поверх трекера,
  завершившись, закривав його UART.
  Menu: тап не рахується, якщо палець від PRESSED відʼїхав > 30 px (`movedTooFar`) — інакше свайп ще й відкривав пункт.
- Інтерактивні консольні Lua-програми: `Shell::setInput(raw)` (транспорт дає неблокуючий читач; telnet — без IAC) —
  підглянуте `interrupted` не губиться, а чекає в буфері; `readByte(timeout)` (Enter -> '\r'), `resetInput()` до/після
  команди (Terminal::submit). Lua `Context::readByte` (ставить cmdLua до open) -> `lua/termlua.cpp`: io.read/io.lines()
  з відлунням, модуль term (getkey з розбором ESC-послідовностей, кольори ANSI, alt-екран, size через ESC[6n; __gc
  відновлює термінал). Без термінала io.read -> ui.input. Демо `data/lua/termdemo.lua`.
- Оболонка як у Linux (shell.cpp): `runList` (`;` `&&` `||` `&` поза лапками, `#`) -> `runPipeline` (`|`, стадії по черзі через
  StringOutput, до 4 МБ) -> `runSimple` (`> >> < 2> 2>> 2>&1`, `/dev/null` — NullOutput). Команди: `sh.o()` — вивід, `sh.fail()`/`err()` —
  помилки в термінал (`term()`) або `2>`, ставлять `status` ($?; 127 — немає команди); `sh.in` — stdin (nullptr — нема), `piped`,
  `cmdName`, `runLine` (xargs/find -exec), `readLine`. Таблиці команд: commands.cpp COMMANDS + `TEXT_/PROC_/NET_COMMANDS` з
  cmd_text.cpp (cat head tail wc grep sort uniq cut tr tee xargs find seq basename dirname test read; власний міні-regex),
  cmd_proc.cpp (ps top jobs kill killall crontab), cmd_net.cpp (curl ping nslookup nc hostname date); хелпери —
  cmdutil.h (parseOpts, Input). `&` -> `shell::jobs::start` (таск "job" 24 КБ PSRAM, своя Shell, вивід у syslog).
  `procs` (system/procs.*) — таблиця процесів: Lua (`luart::open` реєструє, `close` прибирає, kill -> `ctx->killed`), job, cron, сеанс Terminal ("sh", kill -> `Shell::sig` 2 — закрити) і його команда ("cmd", sig 1 — як ^C; interrupted після setInput бачить sig).
  Віртуальні файли /proc /sys /dev — `fs::addVirtual(path, VirtualFile{read, write, stream})` (addProc — обгортка) +
  virtualList/Stat/Open на початку платформних list/stat/open: read -> ESP fmemopen / sim тимчасовий файл "D"; write і
  stream -> ESP fopencookie / sim `_pipe` + потік. Запис приймається при закритті: `fs::close(FILE*)` повертає результат
  (sim чекає потік) — оболонка `>` ("sh: write error", $? 1) і Lua io.open (close -> nil, EIO). Наповнення — `system/procfs.cpp`
  (addSys/addDev: backlight, power_supply, net, sound, vibro, tty/ttyS2/baud, /proc/sys/kernel/hostname; zero random urandom
  ttyS2). Команди beep vibrate gpio i2cdetect — Lua у rom/bin (gpio/i2cdetect — поверх ext). `head -c`. `services/cron` — /etc/crontab щохвилини (час має бути
  синхронізований), команди через jobs. `net::resolve/ping` (ESP esp_ping, sim IcmpSendEcho + iphlpapi). `sys::tasks(&total)` —
  runTime для top (CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS у ядрі). Lua зі stdin конвеєра — `Context::termEcho = false`.
- Мова оболонки (`shell/script.cpp`): lex (сегменти між ; && || & ;; і переносами; here-doc — тіла з наступних
  рядків) -> Parser у дерево `Node` (Simple/If/While/Until/For/Case/Func/Group; `head` — конвеєр перед складеною
  командою, `tail` — перенаправлення / `| далі` після done/fi/esac/}) -> `Exec`. Проста команда — як раніше runPipeline/
  runSimple. `Shell::exec` збирає незакінчене в `pending` (prompt "> "), `runScript` виконує файл цілком (`params`
  зберігаються/відновлюються). `expand` (не const): `$(...)`/`` ` `` — рекурсивно `runProgram` у StringOut, результат
  екранується для split; `$((...))` — `Arith`; `"$@"`. `split(line, &wild)` позначає слова з масками поза лапками ->
  `globArgs` після перенаправлень. `read` у циклі — `Shell::readInputLine` (курсор по `in`). break/continue/return —
  лічильники в Shell, `stopping()`. Утиліти `shell/cmd_more.cpp` (MORE_COMMANDS): sed, awk (свій інтерпретатор: лексер
  з regex/ділення за попереднім токеном, дерево AExpr/AStmt), less, diff
  (LCS після спільних префікса/суфікса, межа 4М клітинок), md5sum/sha256sum/cksum/base64, du, stat, ln -s (.link), watch,
  time, yes, rev, printf. Regex — `reFind/reMatch` з cmd_text.cpp (без груп).
- Пакет `lc` (bin/lc.lua -> /usr/bin, команда `lc [DIR [DIR2]]`, ліва панель — cwd) — Lua Commander: двопанельний mc на term/fs/io (копія/перенос
  рекурсивно, між томами — копія+видалення; перегляд до 256 КБ). Цифри 1-8/0 дублюють F-клавіші. Вивід буферизований:
  свій ANSI (обгортка `term` у скрипті), кадр — одним term.write перед getkey (кожен term.* — окремий пакет telnet).
- GIF-шпалери — як Lua-шпалери: свій таск "wallpaper" декодує gifdec LVGL (`gd_*`) у два буфери RGB565_SWAPPED і віддає
  `luaFrame()` -> `ui::pushWallpaper`; під час анімацій меню/переходів кадри стоять (див. вище).
- «Скинути стан» (appconfig.reset_state: лише ~/appdata/.../state) і «Стерти дані» (clear_data: уся папка appDir —
  state, config, data/, напр. тайли трекера) — пункти є завжди: сторінка пакета, довгий тап на робочому столі, деталі Files.
- `apps/textviewer` — текстові файли (до 64 КБ; `isTextFile` — без NUL, мало керівних), Files відкриває невідоме, якщо текст.
- Сервіси — `system/svc.*` (замість колишнього services/autorun): одна таблиця вбудованих (wifi telnet ftp web cron syslogd —
  enabled/setEnabled/status) і Lua-сервісів (`/etc/services.d/NAME`: exec, enabled, restart no|on-failure|always, desc).
  Lua-сервіс — таск "svc" 24 КБ PSRAM, перезапуски в тому самому таску (пауза 5..60 с); `Context::service/stopRequested/setStatus`;
  м'яка зупинка: stopRequested -> service.stopping(), luart::sleep прокидається, цикл прелюдії виходить, service.on_stop();
  сторож "svc stop" через 5 с ставить kill (aborted). Лог — "[NAME] ...".
  Shell `service` (Lua `rom/bin/service.lua`): list, NAME status|start|stop|restart|enable|disable [--now]|log|restart-policy, add, remove, reload
  (enable/disable — як systemctl: лише автозапуск, `--now` — ще й старт/стоп; Lua `service.enable(name, now)`; у GUI «Автозапуск», «Рестарт»).
  Пояси — `nilka::timesync::zones()` (спільні для Settings і `timedatectl`, Lua time.zone/set_zone/zones); `wifi txpower`.
  Lua `service.*` — openService у modules.cpp. UI: `rom/apps/services` (Settings -> Застосунки -> Сервіси; сторінка сервісу).
  Демо — `data/lua/heartbeat.lua`.
- `ui::pickFile/pickFolder` (`system/dialogs/filepicker.*`): одне вікно, корінь /home /sd /flash, папки з "/", фільтр розширень;
  колбек через post після close. Lua `ui.pick_file/pick_folder`. Settings -> Система -> Сховище -> Домашня папка — pickFolder.
- Файли й pickFile: корені `home/ sd/ flash/`, папки з "/" (як ls -F), заголовок — повний шлях; fs::list — папки першими, за
  іменем без регістру; shell ls — усе разом за іменем (-S розмір, -r навпаки).
- Lua `service` (Keira): name, interval (замість fps у циклі прелюдії), list() (`luart::setServiceList`, дає autorun).
  `state = state or {}` — метатаблиця _G.__newindex чіпляє save/load/reset до нової таблиці.
- Користувачі (`system/users.*`): /etc/passwd, /etc/group, /etc/shadow (`$5$сіль$sha256(сіль:пароль)`; немає файлів — типові
  root/0 (home /home/root) і nilka/1000 (home /home/nilka; useradd — /home/NAME, створюється одразу; домашні всіх — ще й при старті в users::begin), пароль "nilka", групи root, sudo(nilka), nilka). Хто діє — uid ТАСКУ:
  `os::uid/setUid` (thread_local; `os::startTask` передає uid нащадку, `runInternal` — flashio з uid того, хто кличе), системні
  таски — 0. Права — хук `fs::setAccessHook` у `fs::writable` (платформні open/remove/mkdir/rename і virtualOpen): не-root не
  пише в /etc /var /usr /sys (+ справжні /flash|/sd/{etc,var,usr}, без регістру) і в /home поза своєю домашньою (справжні шляхи; кеш
  БД користувачів 2 с — хук питає домашню на кожен запис) і не читає
  /etc/shadow; `users::AsRoot` — тимчасово root (сам users.cpp). Lua: обгортки io.open/io.lines/dofile/loadfile/os.remove/
  os.rename перевіряють `fs::writable` (accessDenied — noinline); `protectSystem` у runtime.cpp загортає системні функції
  (sys.reboot, prefs.set, wifi.*, service.start..., ext.pair..., pkg.install/remove, users.add...) у `l_rootOnly`; prefs.get/list —
  паролі WiFi лише root. Shell: `Shell::uid` (новий — uid таску), `become`, `suStack` (exit повертає), `sudoUntil` (5 хв),
  `readPassword`; таск "cmd" ставить собі `sh->uid`; `needRoot(sh)` у C++-командах (reboot mount umount mkfs usbdrive dmesg -E/-D);
  `su`, `sudo` — C++ (commands.cpp, runAs/pushUser). Terminal: `Terminal(out, autoLogin, name)` — "" -> login:/Password:
  (`users::check`), консоль — "root"; після входу `loggedIn` (домашня папка, procs::setOwner). procs: `uid` власника, ps USER,
  kill/killall — `procs::mayKill`. GUI (LVGL) — root; luarunner і Lua-шпалери — `users::become("nilka")`; сервіси — `user=`
  (svc Unit, AddOptions::user, Lua opts.user), cron — root. Lua `users.*` (userslua.cpp), `term.getpass`; Lua-команди
  whoami id groups passwd useradd userdel usermod (rom/bin); reset.lua видаляє /etc/passwd|group|shadow. Settings -> Користувачі
  (settings.cpp: makeUsersMenu/makeUserMenu — пароль, sudo, додати/видалити). Перевірено в sim: telnet (su/sudo/passwd/права),
  FTP (ftplib), Web (401/403).
- Вхід в інтерфейс (`apps/login`): `users::session()` — хто на екрані; `login::start()` при старті — автовхід (prefs "ui"/"autologin",
  за замовч. nilka; "" — LoginApp: увімкнені користувачі, root останнім -> TextInput пароль), `login::logout()` — rebuild({LoginApp}); Іконка користувача — `~/.face` (символ LVGL або шлях картинки; `users::icon/setIcon`, `login::iconOf/makeIconPicker`),
  заголовок робочого столу — `login::sessionTitle()` (символ + ім'я, оновлюється в onShow). `login::changeUser()` («Увійти як…») — LoginApp поверх, з «назад» (передумав / не той пароль — назад);
  без сеансу openSettings ігнорується. LVGL лишається root; від імені сеансу — luarunner, Lua-шпалери, dataHome (root -> сеанс).
  Системні дії з екрана — `ui::requireAdmin(fn)` / `ui::adminOnly(cb)` (`system/dialogs/auth.*`, як polkit): сеанс із sudo — одразу,
  без sudo — TextInput «Пароль root» (users::check("root")), пам'ять 5 хв, `forgetAdmin` при вході/виході. Загорнуто:
  Settings Мережа/Пристрої/Застосунки/Сховище, Дата й час, Ім'я, Скидання, користувачі (крім «Вийти» і свого пароля), у Files —
  Format, USB drive, .zip. Ядро перевіряє саме (`os::requireRoot(what)` — не root: лог "what: permission denied", false):
  prefs put/remove/clear (`prefs::writable` — лише root), network set*/connect/disconnect/forget, timesync::setTimezone,
  ext setSource/setEnabled/startPairing/forget, sys::reboot, svc start/stop/restart/setEnabled/setBoot/setRestart/add/remove/reload,
  pkg install/remove. Екран — root-демон (як polkitd): пускає через requireAdmin; Lua rootOnly/needRoot — ранні гарні помилки.
  Files змінює файли під `AsFilesUser` (без sudo — uid сеансу, з sudo — root).
  Особисті налаштування — `users::prefInt/prefString/putPref*(base, key)`: файл `~/.config/nilka/<base>.conf` користувача
  сеансу (key=value, кеш 2 с, запис через fs — права як у файлів), немає / до входу — спільний prefs "<base>"; так wallpaper, statusbar, sound (feedback), "ui"/"lang". login::switchTo -> applyPersonal (loadLanguage,
  statusbar::reload, feedback::reload) + rebuild + wallpaper::apply. Автовхід «Off» = "". Вимкнений — "!" перед хешем
  (`users::enabled/setEnabled`: не останнього ввімкненого, не сеанс; вимкнули автовхідного — автовхід ""), Lua users.set_enabled(name, bool) /disable,
  `usermod -L/-U`. Третій типовий — mira (1001, без sudo, вимкнена, пароль nilka; лише без /etc/passwd).
- Залізо: `sys::has/satisfies/missing/capabilities` (`system/caps.*`; screen round touch encoder keys audio buzzer vibro btaudio
  wifi sd psram uart|serial ext, "a|b" — будь-що), Lua `sys.has/capabilities`. Пакети: `requires = {...}` в install.lua
  (`pkg::Info::needs` — слово requires зарезервоване в C++20; .info "requires="), pkg::install відмовляє без force; pkg.lua
  перевіряє до завантаження, search `[-]`, info «Requires». `nilka.gui` (Context::gui: luarunner і шпалери — true) і `nilka.need_gui()` (прелюдія: не з екрана — stderr + exit 1) — застосунок сам вирішує; rom/apps і графічні пакети кличуть need_gui. Маніфест `-- @requires` (`Manifest::needs/runnable`): робочий
  стіл ховає, Files (`runLua`) питає «Запустити все одно?», aboutRows — «Треба» / «Немає».
- `nilka::prefs::list(ns)/clear(ns)` (ESP — nvs_entry_find; всі наші значення — рядки). shell `prefs list/get/set/rm/reset`.
- `/rom` — вбудовані файли ОС (лише читання): `rom/` -> `tools/romfs.py` (pre-script) -> `src/system/romfs_data.h` (не в git) ->
  `sys::mountRom()` (src/system/romfs.cpp, після nilka::begin) -> `fs::setRom`; ESP: окремий VFS НЕ можна (CONFIG_VFS_MAX_COUNT 8,
  дев'ятий — abort у esp_vfs_lwip_sockets_register, цикл перезапусків), тож real("/rom/x") = "/flash/.rom/x" і проксі /flash
  віддає з rodata (fd 96..111); sim — папка `rom/` з кореня (hostPath).
  `rom/bin` — у кінці PATH (системні Lua-команди: reset pkg service wget curl ping nslookup/host nc hostname wifi ifconfig ext
  top crontab prefs screenshot lscpu lshw neofetch less/more md5sum sha256sum cksum base64 hexdump — C++-версії
  видалено, cmd_ext.cpp теж; `help` дописує програми з PATH), `rom/lua` — у кінці package.path (getopt, termui).
  На C++ лишились: вбудовані оболонки, файлові/текстові утиліти (ls cp cat grep sort sed awk diff find xargs test...), ps kill
  jobs free df uptime reboot mount mkfs usbdrive dmesg date uname lua sh.
  API для них: sys.heap/tasks/inputs/audio, sys.info (+os version compiler lvgl reset_reason width height round sd),
  wifi.enabled/set_enabled/scan/connect/disconnect/forget/hostname/set_hostname/mac, net.resolve/ping, ext.status/set_enabled/
  pins/pin/pair/pair_stop/forget, term.isatty/stdin; `Context::pipeIn` — stdin конвеєра як є (`io.read("a")` без
  перекодування \n -> \r), `Context::outTty` — stdout на термінал. Команда з PATH — `lua --shell-cwd FILE` (вставляє runSimple): cwd = папка оболонки, не скрипта.
  Lua-команди: `io.stdout/io.stderr` (Context::err = sh.err()), `os.execute`/`io.popen` (`lua/procio.cpp`, `Shell::runChild` —
  нова Shell з копією cwd/env; popen "r" виконує одразу, "w" — при close), `$?` — exitCode / помилка 1 / інакше 0.
  Скидання — Lua `rom/bin/reset.lua` (команда `reset`, -k -y -r -n, getopt) — стан «новий пристрій»: усі пакети з даними
  (pkg.remove purge), наші простори prefs (не з '.', не phy/misc; -k — без "wifi"), увесь вміст /sd і /flash {etc,var,usr,home,tmp}
  (справжні шляхи, не bind; + перенесена домашня fs.home()), потім mkdir типових домашніх. Медіа в корені SD, /flash/lua — лишаються. `sys::factoryReset(keepWifi)` лише запускає його job-ом з `-y --reboot`
  (Settings -> Система -> Скидання налаштувань -> ask); `prefs reset` — `reset -y`. Lua `prefs.*`, `fs.remove_all`, `os.exit(code)` -> `$?`.
- GIF — `LV_USE_GIF`, lv_gif у MadPlayer (файл цілком у PSRAM, масштаб під екран). MJPEG — MadPlayer (videoview.cpp): таск "video"
  (core 1, як "lua push") шукає SOI/EOI, `ui::JpegFrameDecoder` (`system/jpegframe.*`: ESP — esp_new_jpeg з ядра, RGB565_BE;
  sim — TJpgDec), два буфери + `ui::pushFrame`, ~30 к/с, по колу; тап — пауза.
- `system/wallpaper.*` — шпалери під УСІМА звичайними екранами: ОДИН lv_image на lv_layer_bottom (+ колір шару), звичайні
  екрани (AppManager::create -> `wallpaper::attach`) прозорі; поки шпалери є, AppManager міняє OVER/OUT-анімації на MOVE
  (меню не накладаються, шпалери малюються раз на кадр — раніше по картинці на кожен екран лагало). Пігулок під пунктами
  меню більше немає (setBackdrops прибрано) — читабельність дає тема (`system/theme.*`). Тема — папка з theme.lua (лише
  дані: load у порожньому _ENV, хук кроків; name, base dark|light, colors{primary secondary text text_dim surface surface2 move move_text},
  highlight true|false, wallpaper{file fit | script | color}, preview) + файли; пошук ~/.local/share/themes > /usr/share/themes (пакети: themes/
  архіву, `pkg::themesDir`, `kind = "theme"` в install.lua -> index.lua -> 7-ма колонка `pkg avail`) > /rom/share/themes
  (dark, light). Особисте "ui"/"theme" = id; `theme::load` при вході — лише кольори (lv_theme_default + `theme::text/textDim/
  surface/surface2` у Menu, Title, ask, textinput, numberinput); `theme::set` — ще й шпалери теми (тема замінює шпалери).
  Lua `ui.theme/themes/set_theme` (rebuild + relaunch, як мова); Settings -> Екран -> Тема (мініатюри, «Ще теми» — лише коли `pkg avail` має невстановлені ->
  packages.lua themes). Статусбар і notify — темні пігулки в будь-якій темі. Пакети тем — theme-starwars, theme-it, theme-matrix (nilka_pkgs; Lua-шпалери).
  Вибраний пункт меню — однаково на обох екранах (`Menu::setTone`): `highlight` теми — підкладка primary (текст чорний, якщо
  акцент світлий; круглий — нерухомий об'єкт `hl` у центрі, ширина переходить між пунктами), false — текст primary; перенесення —
  `move`/`move_text` (типово secondary і контрастний). Решта й заголовок — без підкладок. Карусель: центри пунктів у px (`calcCenters`), риска 10 px, підпис групи 0.6 пункту.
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

- Заставка бездіяльності (`system/screensaver.*`, не плутати зі splash): порожній прозорий fullscreen `SaverApp` + `wallpaper::setOverride(file)`
  (.lua / картинка / GIF на весь екран, `Context::wallpaperFull`); той самий Lua, що й шпалери, на круглому не перезапускається. Особисте
  "screensaver" file/minutes; `theme::set` ставить `screensaver = {file, minutes}` теми або прибирає. `onInput` у dispatchInput ковтає ввід, що розбудив.
  Не вмикається (і екран не гасне), поки верхній застосунок просить — `App::setKeepAwake(shared_ptr<ui::KeepAwake>)`: Lua
  `screensaver.inhibit(bool)` (один на скрипт — усі його вікна, `Context::keepAwake`; сервісам — помилка), MadPlayer під час відео;
  полотно саме не блокує — або USB-накопичувача. Накрили застосунком — закривається через
  600 мс (видалити екран під час анімації переходу — зависання LVGL). Settings -> Екран -> Заставка (`rom/apps/screensaver`), Lua `screensaver.*`.

- Вимкнення екрана (12.2026): особисте "screensaver"/"off" (хв, 0 — ніколи, типово 5; заставка — 2) -> `ui::setScreenPower` (screensaver.cpp `tickOff`):
  flushCb/pushFrame відкидають кадри, luaFrame чекає; будить ввід (ковтається), новий застосунок (`AppManager::open`), повідомлення — ні.
  `Display::setPower`: Knob — підсвітка 0 + DISPOFF; Лілка — GPIO46 = 0 (екран, підсвітка і звук), після ввімкнення — `panelInit()`
  заново; `NILKA_POWER_AUDIO` — поки щось звучить, не вимикати. Lua `screensaver.get().off/screen`, `.screen_off()`; Settings -> Екран -> Гасити екран.

- mDNS (`nilka::mdns`, `mdns_svc.h`: ESPmDNS / sim — лог): network при Connected -> `network::announce()` (ім'я + _telnet/_ftp/_http
  для увімкнених; сервіси викликають announce у setEnabled), при втраті — end. Ім'я — prefs "wifi"/"host" ("" — `nilka-xxyyzz` з MAC,
  щоб кілька пристроїв не конфліктували), `wifi::setHostname` до увімкнення радіо. Потужність — prefs "wifi"/"txpower" (чверті дБм, 0 — ядро),
  Settings -> Мережа (WiFi; Сервери: Telnet, FTP, Web); у WiFi — Power (до 19.5 дБм, більше S3 не дає); ім'я — Система -> Ім'я.
- `services/web` — HTTP 80 (sim: 80, зайнятий — 8080), prefs "web"/enabled, Basic — користувач ОС (OTA — лише root, інакше 403), один клієнт; `/` сторінка (XHR upload), `/info` JSON,
  `/screenshot.png`, POST `/update` (тіло = firmware.bin, потрібен Content-Length) -> `nilka::ota` (Arduino Update; sim пише nilka_ota.bin) -> reboot.
  Таск 8 КБ внутр. (пише flash). UI — `rom/apps/servers`.
- Скріншот: `system/screenshot.*` — `ui::captureScreen` (flushCb копіює px у captureBuf до swap, повний lv_refr_now), lodepng
  (`LODEPNG_NO_COMPILE_CPP`) -> `~/screenshots/ДАТА_ЧАС.png` (`users::dataDir`) (без часу — shot-NNN). Select+Start (Лілка), палець + поворот енкодера (Knob; не в Lua-полотні — там це керування ігор), shell `screenshot`, Lua
  `sys.screenshot`, web `/screenshot.png`. `fs::formatSd()` (esp_vfs_fat_sdcard_format) — Files -> sd/ властивості -> Format, shell `mkfs /sd`.
- `nilka::crypto` (md5/sha256/crc32/aesCbc/random/hex/base64; ESP mbedtls, sim BCrypt). `net::connectTcp(host, port, timeout, err)`.
- Lua `netlua.cpp`: net (fd + тайм-аути в реєстрі, закриваються в __gc), mqtt (власний 3.1.1, QoS 0-2 без повторів, черга 64),
  crypto (Keira: hex(IV+AES-CBC PKCS7)); на Lua (рядок NETLUA): httpserver, transforms (a b c d), geometry. `display.image(img, x, y, t)` —
  зворотне відображення по рамці, опора — (x, y); Keira `draw_image_transformed`. Тест mqtt — локальний брокер на python (без зовнішніх).
- Робочий стіл: спільний `/home/public/desktop` (`users::publicDesktop`; ярлики пакетів `pkg.desktop`,
  бачать усі, прибрати — requireAdmin) + свій `~/desktop` (`users::dataDir("desktop")`), разом за назвою, однакова ціль — раз. Імена
  public/shared/nobody/daemon/bin/sys/... зарезервовані (validName). ярлики `.link` (`fs::isLink/readLink/makeLink`), Files -> деталі ->
  «На робочий стіл»; Menu — прибрати (ask). `FileManagerApp::openPath(path)` — спільне відкриття (папка/lua/медіа з сусідами/текст/.link -> ціль).
- Переклади Lua (`system/lua/lang.*`): ключ — англійський текст; `lang/<скрипт>.<мова>.lua` або `lang/<мова>.lua` поруч зі
  скриптом (мова "en"/"uk" = `ui::language()`; `languageShort` — "ua", але файли — uk), читається окремим порожнім станом Lua
  (лише дані), кеш шлях+розмір. `_(s, ...)` — C-замикання з таблицею (format при аргументах), `nilka.lang`. `readManifest`
  перекладає name/desc/label/help/unit і `optionLabels` (options — значення). У скриптах `for _, v` затіняє `_` -> `_i`.
  Перекладено: asteroids, cat, climate, craters, tracker, lc (маніфести й тексти — англійською).
- Аргументи: `luart::splitArgs/splitCommand/joinArgs` (лапки; рядок-наявний-файл — шлях з пробілами). `.link`: рядок 1 — ціль,
  рядок 2 — аргументи (`fs::readLinkArgs`, `makeLink(dir, target, args)`); Files -> LuaRunnerApp(path, args).
  Сервіс: `exec=скрипт арг...` (Unit::args), `svc::add(..., AddOptions{args, restart, desc, enabled, start, replace})`.
- Заставка (`system/splash.*`): `/flash/boot.gif` (data/boot.gif — своя, `tools/gen_boot.py`; більшою за 1:1 не робиться; `splash::wait` — рівно один цикл, не менше 1 с) на чорному екрані від ui::begin до робочого столу
  (statusbar схований; hide — lv_obj_delete_delayed 600 мс).
- Пакети (`system/pkg/`): `zip.*` — центральний каталог, stored/deflate (lodepng_inflate зі складу LVGL, `LODEPNG_NO_COMPILE_CPP`),
  CRC, файл цілком у PSRAM (до 8 МБ). `pkg.*` — поля install.lua в пісочниці (base без load/dofile + string/table/math,
  title/desc — рядок або {en, uk}), хуки install/upgrade/remove у повному luart-стані з таблицею `pkg` (copy write mkdir desktop
  service read exists files log; upvalue — Installer*). Облік: `/var/lib/pkg/NAME.{info,list,lua}` (list: "f шлях", "d нова
  папка" — лише створені пакетом, при видаленні — якщо порожні, "a app_dir" — removeAll, "s сервіс"). Встановлення —
  `/usr/apps/NAME` (`fs::USR` — вбудований bind як /tmp: /sd/usr, без картки /flash/usr). Оновлення видаляє старі файли (сервіси зупиняє, повторно оголошені — replace),
  невдале оновлення прибирає пакет повністю. remove — хук, сервіси, файли; purge — `dataDirs` (appDir(script, create=false)).
  Shell `pkg` — Lua `rom/bin/pkg.lua`, Lua `pkg.*`/`desktop.*` (`lua/pkglua.cpp`, C++-об'єкти в userdata з __gc — `box<T>`),
  GUI `rom/apps/packages` (Settings -> Застосунки -> Пакети; Lua, дії блокують екран до кінця; Files: тап на .zip-пакет ->
  `packages.lua install FILE`) — обгортка:
  репозиторії лише в pkg.lua (GUI кличе `pkg avail` — рядки з табуляцією, `pkg install NAME`, `upgrade`, `update` через
  `Shell::runChild`), zip/remove — ядро pkg::install/remove. Залежності — лише в ядрі: `pkg::parseDep/versionOk/neededBy`
  (Lua `pkg.dep/satisfies/needed_by`), pkg.lua і GUI їх кличуть. RepoApp — «Доступні».
  Збирання — `tools/mkpkg.py DIR` (NAME-VERSION.zip), приклад `packages/hello`.
  bin/ архіву -> `pkg::binDir()` (/usr/bin; pkg.dirs() — і в хуках). 
  Репозиторії (rom/bin/pkg.lua): /etc/pkg/sources.list (немає — https://raw.githubusercontent.com/drronnie85/nilka_pkgs/main),
  BASE/index.lua (лише дані, load з порожнім env; {packages = {{name, version, title, desc, author, depends, file, size, sha256}}}),
  кеш /var/lib/pkg/lists; update/search/install NAME (залежності, sha256 через crypto.sha256, /tmp)/upgrade/sources, source add|rm.
  Репозиторій — ../nilka_pkgs (github drronnie85/nilka_pkgs): packages/NAME/{install.lua, app/|bin/}, `python tools/build.py`
  -> відтворювані pkgs/*.zip + index.lua (фіксовані дати; LF через .gitattributes). Там: asteroids cat climate craters lc tracker
  (прибрані з data/ і /rom). Бібліотеки: `lib/` архіву -> `pkg::libDir()` (/usr/lib; у package.path
  після cwd, Lua `pkg.dirs()`). Пакет `gps` (12.2026): порт читає один сервіс
  `gps` (app/serve.lua; розбір NMEA+UBX — app/parser.lua), стан роздає рядком service.set_status; lib/gps.lua — лише читання (read/position/
  text, API — README nilka_pkgs), скільки завгодно програм одразу. Налаштування — @config застосунку. Віджет ставить праворуч перед extension
  хук install (remove прибирає). У /usr/apps/gps і віджеті бібліотека — dofile("/usr/lib/gps.lua"): require("gps") знайшов би їх самих.
  Перевірено на Knob: u-blox на модулі C3 (TX -> GPIO4), NMEA; UBX — лише на тестових даних. tracker 2.0 залежить від нього. pkg.lua: залежності з версіями (ставить/оновлює ланцюжок), remove без -f
  відмовляє, якщо потрібен іншим, autoremove, info «Needed by»; sources.list створюється з типовим URL при першому запуску.
  Історія термінала — `Shell::historyFile()` ($HISTFILE / $HOME/.sh_history), Terminal::loadHistory після profile,
  appendHistory на кожну команду; shell `history`. os.execute без захоплення/stdin віддає дочірній Shell термінал
  батька (`runChild(..., tty)` — setInput поверх Context::readByte): lc F4 -> nano. nano — пакет `nano` у nilka_pkgs
  (bin/, бере termui з /rom/lua), у /rom його немає.

- Архіви й резервні копії: `zip::Writer` (system/pkg/zip.*: deflate lodepng до 1 МБ, крім стиснених; більші — stored потоком з
  дописуванням CRC; Reader розпаковує stored потоком), команди `zip`/`unzip` (`shell/cmd_zip.cpp`, ZIP_COMMANDS; unzip — safeName,
  без -o не перезаписує). `rom/bin/{backup,restore}.lua` (root; спільне — rom/lua/backuplib.lua): список файлів складає Lua (без CACHEDIR.TAG — `fs.cache_dir()`,
  bind-монтувань, -x) -> `zip -@`; -k N — ротація; `restore FILE PATH` — без скидання; архів з іншого пристрою (mac) — ssh/ext/host свої; /etc /home /usr /var/lib/pkg + prefs (nilka-backup/
  prefs.lua, info.lua — читаються load з порожнім env); restore = `reset -y` + `unzip -d / ARCH etc home usr var` + prefs.set;
  архів у стираних папках — спершу копія в корінь тому. `/sd/backup`, `/flash/backup` — читає й пише лише root (users.cpp
  SECRET/PROTECTED_REAL). Settings -> Система -> Копія (Створити / Відновити). Перевірено в sim і на Knob (12.2026).
- `/etc/hostname`, `/etc/timezone` — віртуальні (procfs addEtc): окремий віртуальний файл у звичайній папці — `fs::isVirtual`
  дивиться таблицю, `addMountPoints` додає їх у лістинг замість справжніх; значення в NVS. hostname — `network::validHostname`
  (RFC 1123, до 32), timezone — `timesync::resolveZone` (назва / IANA `Zone::id` / POSIX TZ).

- Аудит безпеки (12.2026) — виправлено: Lua без `debug` (знімав обгортки getupvalue), HARDEN у runtime.cpp (після
  protectSystem: io.input/io.output через обгорнутий io.open, load/loadfile/dofile лише "t", require — свій searcher з raw
  loadfile у режимі "t", без C-модулів); `fs::allowed` дає хуку `canonical()` шлях (FAT відкидає крапки/пробіли в кінці
  частин: `/sd/etc./shadow.`), `zip::safeName` теж; `ui.launch/ui.open` — лише Context::gui або root (`needScreen`),
  "text" — перевірка читання з uid скрипта; `http` worker — uid подавача на кожну задачу; `users::checkRemote(name, pass,
  IP)` — telnet/FTP/web, 5 невдач -> блок 30 с, подвоєння до 15 хв; check — сталий час, невідомий користувач теж хешує;
  попередження про типовий пароль (Terminal); web OTA — Origin; FTP PASV — лише з IP керівного; zip — межі в uint64,
  inflate max_output_size; backup — тимчасові файли в /sd/backup/.tmp-*. Також mDNS: без MDNS.end()+begin() на кожен
  announce (паніка esp_timer при `service ftp start; service web start`) — ім'я/сервіси міняються на місці, під м'ютексом.
  Далі (рішення користувача 12.2026): сервіс root — лише з `users::rootOnlyPath` (/usr /etc /rom /var, домашня root;
  перевірка в svc::add і startUnit — інакше `user=`); домашні папки приватні (mayRead: у /home — список, своя, /home/public;
  fs::list теж через хук). Telnet типово вимкнено (рішення користувача 12.2026). Свідомо лишено: типовий пароль `nilka` (лише попередження
  при вході); telnet/FTP без шифрування (є SSH); OTA без підпису.

- Екран і термінал (`Context::screen`, Lua `nilka.screen`): право показувати на екрані — gui (luarunner, шпалери), сервіс
  `screen=yes` (svc Unit/AddOptions/Info, `service add -s`, Lua opts.screen), `lua --screen` (root). Без нього `needScreen`
  (runtime.cpp) у C: полотно (display.cpp canvas()), ui.Menu (menu_new), statusbar.add, усі ui-діалоги — помилка; а
  `tui.cpp` (openTextUi, після openKeira) заміняє ui.alert/ask/input/menu/pick_*/view_text/notify/require_admin/config
  текстовими (term.readline/getpass; є Context::readByte) або nil + sys.log (немає термінала). Сервіс зі screen — "[ім'я] "
  у заголовках. ui.config без екрана — appconfig.edit_text. ui.launch/open — screen або root (`needScreenOrRoot`).
  `nilka.need_gui()` лишився як рання перевірка (за nilka.screen).

- `lilka_enc` (`boards/lilka_encoder.h` поверх lilka_v2.h; без звуку/баззера/вібро, панель без інверсії — `NILKA_LCD_INVERT` 0; LILKA_ENCODER у Keira, ../keira) — Лілка з екраном 320x240 (без зсувів) і
  енкодером замість кнопок: `NILKA_ENC_QUADRATURE` (A 6, B 5, табличний декодер, крок — повний період), `NILKA_ENC_BTN` 4 ->
  події кнопок у input.cpp: клік — A (на відпусканні), утримання 500 мс — B, натиснути й крутити — ← →; KeyUp через 40 мс.
  HAS_KEYS = 0. Sim: `nilka_sim_lilka_enc`, Z/Enter — кнопка, сценарій `btn 1|0`. Menu/Home/Settings з неї поки недосяжні. TextInput:
  обертання йде по всій клавіатурі підряд. На залізі НЕ перевірено.
- Lua ui.Menu: clear() + add... відкритого меню — відкладена перебудова (`menuCommit` у modules.cpp: на wait/selected/move): той самий вид
  пунктів — міняються лише тексти, вибір користувача не збивається. dispatchInput: змінився верхній застосунок — дотик, якого LVGL не
  бачив, скидається (`lv_indev_wait_release`), інакше «тап-привид» по меню під ним.
- Шрифти теми (`system/themefont.*`, theme.lua `fonts = {[14] = "x.fnt", ...}`): формат NFNT v1 (bpp 1/4), робить `tools/mkfont.py` (TTF/BDF/
  u8g2); чого немає — Montserrat. Увесь UI бере `ui::theme::font(N)`, Lua-полотна застосунків — Montserrat, віджети статусбару — шрифт теми.
- Оболонка: tar/gzip/gunzip/zcat (`cmd_tar.cpp`, потоковий deflate — `gzstream.*`), `cp -r`, кілька джерел у cp/mv; Lua — netstat traceroute httpd
  cal bc sync (API `net.trace`, `net.connections`). `screen` (`cmd_screen.cpp`: таск з Terminal, кільце 16 КБ, до 4; клієнт —
  `Shell::rawKeys/readRaw`; Ctrl-A d/k/a). ^C у Lua: скрипт, що перехопив "interrupted" pcall-ом, має 1 с на підсумок (`abortThrown`).
- Звук Lua — власність скрипта (`Context::voices`, usedRtttl/Buzzer/Vibro): кінець скрипта й `audio.stop()` зупиняють лише свої голоси
  (раніше будь-який скрипт, завершившись, глушив усіх). Сервіс-скрипт, що довго живе, — `collectgarbage()` у циклі: сміття Lua росте, поки GC не
  прибере (пам'ять тане). `m:select()` до show() діє.
- Пакет `airalert` (nilka_pkgs): «Тривога» — застосунок, сервіс (`airalert.lua --service [BASE]`, user nilka, screen) і віджет. siren.pp.ua/api/v3
  (без ключа, ліміт 50/хв): тривоги — ПО РАЙОНАХ, `alerts/<область>` їх не бачить -> для області `alerts` цілком і свої райони (core.lua);
  `activeAlertLevels` Red/Yellow -> ракети / дрони (типу цілі API не дає). Відбій — дві відповіді підряд; збій зв'язку не показується: лишається останній стан, у застосунку — час останньої відповіді.
  Тривога — `alert.lua` (повний екран 5 с, запускає сервіс через ui.launch), відбій — notify; віджет — ракета / літак / нічого.
  services в install.lua пакета: `user`, `screen`. Перевірено на вигаданому сервері (sim) і живому (Knob).
- luarunner: скрипт, що завершився мовчки (бібліотека, getopt.lua), сам закриває консоль. usbdrive: `sdRawOpen` знімає VFS картки й чекає 500 мс
  перед розмонтуванням (гонка з відкритими файлами).
- Фізична клавіатура (12.2026): `nilka::kbd` (kbd.h, lib) — драйвер (sim `--kbd`, згодом BLE / USB) подає коди USB HID (`set`/`report`), таск
  input робить KbdDown/Up/Repeat (`e.kbd.{code,mods}`). `fromKeyboard` в ui.cpp: розкладка -> застосунок (onEvent) -> кнопка (`keyEvent`:
  стрілки, Enter A, Esc B, Tab Select, F1 Start, F2 D, Home C; PrintScreen — знімок). Текст — `ui::keyboard::text(e)` (поля `keys`/`shift` розкладки;
  Win+Space, Alt+Shift, Caps Lock). TextInput ховає екранну клавіатуру, поки друкують. Lua `keyboard.read/connected`, `ui.inject("kbd", code, mods)`;
  сценарій sim: `kbd КОД [МОД]` (hex), `type ТЕКСТ`.
- Віджети робочого столу (12.2026): `luart::Widget` (system/lua/widget.*) — спільний хост Lua-віджета (кадр, ліміт, повтор, @config, `tap()`) для
  статусбару й столу; `listWidgets(kind)` — share/{statusbar,widgets}. `apps/desktop/deskwidgets.*` — таск "widgets" (24 КБ PSRAM) живе, поки
  відкрито робочий стіл, і малює, лише поки той видно. Картка — `Menu::addCard/setCardImage`. Вибір —
  `rom/apps/widgets` (додає / прибирає ярлик). Пакети: `widgets/`. Lua `screensaver.wake(sec)` -> `screensaver::interrupt`.
- `apps/terminal` — «Термінал» (робочий стіл, `ui.open("terminal")`): `shell::Terminal` у таску "terminal" (24 КБ PSRAM) від користувача сеансу + `Vt`
  (vt.* — UTF-8/ANSI -> клітинки, історія 300 рядків, без LVGL) -> свій RGB565-кадр, lv_canvas, таймер 30 мс малює лише змінені рядки.
  Шрифти — `tools/mkterm.py` (misc-fixed з u8g2 -> termfonts.inc), рамки малюються кодом. Розмір — особисте "terminal"/font.
- SD: драйвер гнав буфери з PSRAM по сектору — `unaligned_multi_block_rw_max_chunk_size` = 16 + setvbuf 8 КБ (fs::open, Lua io.open): вдвічі швидше.
  Таск, що вживає float, ESP32-S3 прив'язує до ядра, де він зараз, — знімок екрана поруч з відео голодував на ядрі 1: таск "shot" — на ядрі 0.
  Хеш файлів — потоковий `crypto.hash` (rom/lua/hashsum.lua).

## Статус
- Knob: дисплей, тач, енкодер (1 клац = 1 крок) перевірені на залізі. Жести — не перевірені.
- AppManager: перевірено в симуляторі на обох профілях (відкриття, Back, фокус, свайп лише від краю).
- Симулятор: збирається (MSVC, VS 2026 C++ workload) і малює обидва профілі коректно. run.ps1 — UTF-8 з BOM (PS 5.1).
- LVGL оновлено 9.2.2 -> 9.3.0 (заради RGB565_SWAPPED): збирається без змін коду, на залізі не перевірено UI.
- Лілка: на залізі працює (ST7789 80 МГц mode 3, MADCTL 0xA0, X-офсет 20, INVON). GPIO46 (`NILKA_POWER_EN`, LILKA_SLEEP
  у lilka-sdk) = 1 — живлення периферії, без нього чорний екран. Скруглені кути панелі — `NILKA_DISPLAY_CORNER` 40 (відступ статусбару).
  Bluetooth у налаштуваннях статусбару — лише з NILKA_HAS_BTAUDIO (`statusbar::supported`). Порт Лілки — COM6, Knob — COM5, міст — COM9.

- Menu: збирається (sim + ESP); користувач бачив «...» замість тексту — виправлено fitLabel, ще не перевірено.

- Telnet + shell: збирається (sim + обидва ESP), не перевірено.
- ФС + файловий менеджер: збирається (sim + обидва ESP), не перевірено.
- WiFi: збирається (sim + обидва ESP), не перевірено ні в симуляторі, ні на залізі.
- Lua: збирається (sim + обидва ESP), не перевірено.
- УВАГА: НЕ перезаписувати файли через PowerShell Get-Content/Set-Content (UTF-8 без BOM читається як cp1252 —
  кракозябри). Правки — Edit або python з encoding=utf-8.
- Симулятор: MSVC розкручує longjmp помилок Lua через кадри з C++-об'єктами (навіть у вкладеному блоці до lua_call) — псує
  купу (так падав os.exit у dofile). У функціях, що кличуть lua_call/lua_error, C++-об'єкти — в окремій noinline-функції
  (`replacePath` у runtime.cpp). На ESP (GCC) longjmp деструктори не кличе. Діагностика sim: падіння друкує стек (PDB, /Zi);
  `NILKA_TRACE_EXIT=1` — винятки/exit зі стеком, `NILKA_HEAPCHECK=1` — HeapValidate на кожне виділення Lua (і CRT-перевірка в Debug).
  Тести симулятора telnet-ом: перед запуском переконатися, що старого nilka_sim нема (інакше два на порту 23 — «обриви»).
- УВАГА: pio може перезаписати `.gitignore` (бачили після додавання lib_deps) — перевіряти `git status`.

## Далі
Адаптивні компоненти: заголовок (`ui::Title`) і повзунки в меню зроблено (12.2026); Title поки лише в Menu — діалоги
(ask/pickNumber/pickColor) і Lua-полотно мають свої заголовки.

Лінуксове в оболонці (план, 12.2026) зроблено: мова — `shell/script.cpp`, утиліти — `shell/cmd_more.cpp`, /sys /dev, задачі
(^Z fg bg nohup), кілька telnet-сеансів, who/wall; Lua-команди mosquitto_pub/sub, ntpdate (`timesync::syncNow`, Lua
`time.sync`), iwlist, ip (`wifi::ipInfo`, Lua `wifi.status`).
На потом (запит користувача, 12.2026):
- Керування `lilka_enc` (ідеї узгодити після тесту на залізі; кнопку BOOT не використовувати, подвійний клік — ні, затримує клік):
  у Menu натиснути й повернути праворуч — дія Menu (контекст пункту), ліворуч — список ОС: додому / налаштування / знімок екрана;
  TextInput: натиснути й крутити — ряди; ColorPicker: клік — наступна смуга, після останньої OK (зараз зі смуги не вийти);
  Lua `controller` — справжній стан кнопки (для ігор; вихід — утримання 2 с): asteroids (клік — старт/постріл, утримання — тяга; зараз
  не стартує), craters/tracker (клік — що робить енкодер: масштаб / ↔ / ↕), climate (клік — наступне поле, живлення — одне з полів).
- Прокрутка меню: transform_scale прибрано (ScaledView); решта кадру — обхід об'єктів LVGL у кожній з 10-13 смуг, дуга-індикатор
  і картинка з PSRAM. Далі — більші буфери (RAM тепер є) або кеш індикатора.
- Settings на прямокутному (Лілка) після перегрупування (12.2026) — не перевірено; вхід/«Увійти як…» на залізі — не перевірено.
- UI-застосунки на Lua (план 12.2026): системні екрани — Lua у /rom/apps (менше C++, правки без прошивки, ті самі
  service/wifi/pkg API, що й командний рядок). Зроблено: крок 0 (ui.Menu — `LMenu` у modules.cpp: пункти живуть у
  скрипті, open() створює MenuApp, черга подій activate/menu/show/closed, обгортка UIMENU на Lua; MenuApp::add після
  відкриття, remove/clear/select, setOnShow/setOnMenu; ui.pick_number, ui.view_text, ui.require_admin — fn з uid 0,
  /rom — `adminGranted()`, решта — завжди пароль root; `LuaRunnerApp::launch` — без консолі, таск "lua app", print ->
  журнал, помилка -> notify, повторно той самий шлях не запускає) і (1) About (`rom/apps/about`, C++ видалено).
  (2) Status bar, Sound, сервери Telnet/FTP/Web, Wallpaper — `rom/apps/{statusbar,sound,servers,wallpaper}`, C++ видалено;
  API `lua/settingslua.cpp` (statusbar.widgets/set_mode, feedback.*, wallpaper.get/set — особисті prefs сеансу),
  `Menu.on_tick/interval` (wait(timeout) -> "tick"); Settings відкриває їх `romApp(name)`. Усі rom/apps — `nilka.need_gui()`.
  (3) BT-колонка, Розширення — `rom/apps/{bluetooth,extension}`, C++ видалено; Lua `btaudio.*`, `m:selected()`.
  (4-7) Services, WiFi, Packages, корінь Settings з усіма підменю — `rom/apps/{services,wifi,packages,settings}`, C++
  (apps/services, wificonfig, packages, settings.cpp) видалено. API: `lua/systemui.cpp` (ui.launch/open/can_open/user_icon,
  brightness/rotation, language/set_language — rebuild({Desktop}, hold) + `LuaRunnerApp::relaunch` того ж скрипта з аргументом; hold — старий екран видно, доки
  скрипт не чекає у верхньому меню: `AppManager::release` з menu_wait, запас 4 с),
  wifi.scan_start/scan_result/hold/saved/last_error/default_hostname, connect(.., wait=false), fs.info/home/set_home,
  sys.manifest/factory_reset, ui.config(script), pick_number preview="brightness", m.settings (markSettings), on_tick можна
  ставити/прибирати під час показу. `_()` у /rom падає на словник ОС (i18n.cpp) — lang/ лише для нового.
  Цілі Lua — 32-бітні (LUA_32BITS, і float 32-біт): розміри > 2 ГБ — числами з комою (fs.info).
  Налаштування застосунку (@config), деталі, скинути стан / стерти дані — `rom/lua/appconfig.lua` (+ `rom/apps/appinfo` для
  C++), apps/luaconfig видалено; демо dial/list/screeninfo видалено.
  Лишились на C++: login/desktop (старт і відновлення), filemanager (пікери), luarunner, textviewer,
  переглядачі й програвачі (швидкодія), usbdrive.
- Лінуксове в CLI (запит 12.2026; 2-4 з того списку зроблено): (1) SSH: sshd, ключі, scp, SFTP — зроблено; (5) tar, gzip/gunzip (zip/unzip і backup — зроблено); (7) netstat/ss (хто слухає/підключений),
  traceroute, httpd DIR (віддати папку); (9) screen/tmux-подібне: від'єднатися від команди й підключитися з іншого сеансу;
  (10) cal, bc, sync. Зроблено (12.2026): picocom (rom/bin, Ctrl-A Ctrl-X), man (rom/bin/man.lua; romfs.py і sim/run.ps1
  копіюють docs/hardware.md, docs/shell/*.md і docs/lua/*.md у rom/share/doc — не в git; /rom ~296 КБ), Tab для підкоманд
  (Terminal::complete: правила rom/share/complete/CMD, /usr/share/complete, ~/.config/complete; "КОНТЕКСТ: СЛОВА",
  * ... @commands @services @packages @avail @users @files @dirs; найточніше правило перемагає; sudo/nohup/time — пропуск),
  df -h (без -h — 1К-блоки), ls -h/--color (`Shell::outTty()`).
- /rom (12.2026: ~32 КБ сирого Lua у прошивці 3.29 МБ, вільно ~3 МБ у слоті app): (а) стискати deflate у romfs.py,
  розпаковувати при читанні (lodepng_inflate уже є) — ~-20 КБ; (б) у /rom лишити лише потрібне для відновлення
  (pkg, reset, service), решту — пакетами; (в) збірка без вмісту /rom (прапорець, напр. `-DNILKA_NO_ROM` або
  env-змінна для romfs.py): системні команди тоді лежать у /flash (data/ -> uploadfs), PATH/package.path
  їх і так знаходять (/flash/bin, /flash/lua).
- QWERTY-клавіатура (запит 12.2026): Cardputer ADV, USB OTG, BLE; (1)-(3) зроблено, далі (4). Порядок: (1) nilka::input — повні коди клавіш
  (літери, Enter Esc Tab BS Del стрілки Home/End PgUp/PgDn F1-F12, модифікатори Ctrl/Alt/Shift/Fn), подія Text (UTF-8 з
  розкладкою en/uk, перемикання), caps().keyboard; стрілки/Enter/Esc -> Next/Prev/Activate/Back; LVGL KEYPAD-indev + текст
  у фокусне поле; TextInput без екранної клавіатури, коли є фізична; перевірка в sim (клавіатура ПК). (2) Застосунок
  «Термінал» на екрані: shell::Terminal + текстовий екран з ANSI (кольори, курсор, alt-екран) — lc/nano/less/top на
  пристрої; Lua controller + keyboard.read(), term.getkey. (3) BLE HID host (NimBLE) — Knob і Лілка без нового заліза.
  (4) USB host (IDF usb_host + HID boot protocol): у S3 один USB — у host-режимі немає USB-консолі/прошивки; плата має
  давати 5 В на VBUS (Knob/Лілка, схоже, ні — хаб з живленням / Y-кабель; перевірити схеми). (5) Cardputer як плата:
  ST7789 240x135, клавіатура ADV — TCA8418 (I2C, переривання, шар Fn), звичайний — матриця через 74HC138.
  ПЕРЕВІРИТИ: Stamp-S3A, здається, без PSRAM — ОС на неї спирається (LVGL, Lua, кадри, syslog), тоді потрібен легкий режим.

