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

## Інструменти й скіли
- Тести на залізі без рук — [`tools/devtest/`](tools/devtest/README.md): `console.py` (USB root-консоль),
  `serial_read.py` (консоль модуля), `contact_sheet.py` (знімки). Порти: Knob COM5, Лілка COM6, модуль COM14.
- Скіли (`.claude/skills/`): `nilka-build-flash` (збірка/прошивка), `nilka-device-test` (тести на залізі),
  `nilka-pkg-dev` (пакети `../nilka_pkgs`). Викликати `/nilka-...` або вони підхопляться за контекстом.

## Карта коду

Детальний опис підсистем — у [`docs/dev/`](docs/dev/README.md) (раніше розділ «Архітектура» тут).
Перед зміною підсистеми прочитай її файл; пошук — `grep -r ТЕРМІН docs/dev`.

- [Ввід: енкодер, тач, кнопки, клавіатури](docs/dev/01-input.md)
- [Дисплей, екран, поворот](docs/dev/02-display.md)
- [Ядро UI: ui, App, AppManager, os, sim, скріншот](docs/dev/03-ui-core.md)
- [Меню, заголовок, повзунки](docs/dev/04-menu.md)
- [Діалоги й ввід тексту](docs/dev/05-dialogs.md)
- [Статусбар, повідомлення, шпалери, заставка](docs/dev/06-statusbar.md)
- [Lua: рантайм, полотно, прелюдія, модулі](docs/dev/07-lua.md)
- [Звук: аудіо, баззер, вібро, BT-колонка, формати](docs/dev/08-audio.md)
- [Мікрофон](docs/dev/09-mic.md)
- [Файли, монтування, rom, пакети, бекап](docs/dev/10-fs-pkg.md)
- [Мережа й сервіси: WiFi, HTTP, UART, SSH, Web, портал](docs/dev/11-net.md)
- [Оболонка: команди, мова, термінал, задачі](docs/dev/12-shell.md)
- [Користувачі, вхід, права, безпека](docs/dev/13-users.md)
- [Модуль розширення (ext)](docs/dev/14-ext.md)
- [Пам'ять, продуктивність, збірка, плати, застосунки](docs/dev/15-perf-mem.md)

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
