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
- envs: `knob` (default), `lilka`, `lilka_enc`, `tdeck`, `cardputer` (Cardputer Adv, без PSRAM, своє ядро: лише `tools/core.ps1`, docs/dev/16-cardputer.md),
  `knob_core` (Knob зі своїм ядром, +30 КБ RAM: `tools/core.ps1 knob_core`, docs/dev/15-perf-mem.md), `headless`. `pio run -e lilka` / `pio run -e knob -t upload` / `pio device monitor`
- `pio` не в PATH: `%USERPROFILE%\.platformio\penv\Scripts\pio.exe`. Запускати з PowerShell (під Git Bash
  pioarduino не бачить tool-esptoolpy).
- Після зміни build-прапорців — clean. НЕ редагувати platformio.ini під час збірки (pio чистить build посеред компіляції).
- ПК-симулятор: `powershell -File sim/run.ps1 [knob|lilka|lilka_enc|tdeck|cardputer|both|main] [-Zoom 2]` — CMake + MSVC (VS C++ workload),
  LVGL з `.pio/libdeps/knob/lvgl`. Вивід у `build/sim`.
  Сценарій без людини: `nilka_sim_knob.exe --zoom 1 --script "wait 1500; enc 1; tap X Y; drag X1 Y1 X2 Y2; press X Y; release; key I; shot f.bmp; quit"`
  (кадр у BMP — для налагодження UI Claude-ом). `--stdin` — ті самі команди рядками зі stdin (відповідь `@ok`), `text` — видимі написи з
  координатами, `ram RAM PSRAM` — вдавана вільна пам'ять, КБ; `oom КБ` — відмова new від такого розміру; `NILKA_SIM_PORTS=N` — зсув портів серверів (telnet — 23+N): кілька симуляторів водночас.
  Після оновлення LVGL — видалити `build/sim` (у пакета старі дати файлів, MSBuild не перекомпілює -> LNK2019).

## Інструменти й скіли
- Тести на залізі без рук — [`tools/devtest/`](tools/devtest/README.md): `console.py` (USB root-консоль),
  `serial_read.py` (консоль модуля), `contact_sheet.py` (знімки). Порти: Knob COM5, Лілка COM6, модуль COM14, Cardputer COM11.
- Автотести в симуляторі — [`tests/regress/`](tests/regress/README.md): `python tests/regress/run.py [ІМ'Я...]`. Виправив баг — додай перевірку
  до сценарію. Повний прогін — лише за командою користувача.
- Скіли (`.claude/skills/`): `nilka-build-flash` (збірка/прошивка), `nilka-device-test` (тести на залізі),
  `nilka-pkg-dev` (пакети `../nilka_pkgs`), `nilka-reset` (обнулити: бекап, скидання, ключ SSH, пакети). Викликати `/nilka-...` або вони підхопляться за контекстом.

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
- [Cardputer Adv і nilka без PSRAM](docs/dev/16-cardputer.md)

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
- Велика перевірка в симуляторі (25.12.2026, обидві плати, `tests/regress`, 113 сценаріїв): копії/відновлення/скидання, пакети й репозиторій, стіл,
  Параметри, вхід, дозволи, Файли, сервери, розклад, мова оболонки (звірено з bash). На залізі ці виправлення не перевірено.
- Велика перевірка на Knob (26.12.2026): автотести на самому пристрої (`run.py --device COM5`), довга робота (`soak.py`), 115 сценаріїв у sim.
  Знайдено й виправлено: падіння при завершенні тасків зі стеком у PSRAM, фонові `cmd &` тримали RAM, кожне відкрите меню губило 5-13 КБ PSRAM
  (маска заголовка), зміна теми зрідка валила таск lvgl (`ui::post` без замка). Після виправлень — година soak без жодної проблеми. Падіння пише `/var/log/crash.log` (таск, стек). Витік шукати: `soak.py --leak N`. Лілка — не перевірено.
- Lua за потребою, спільний стан віджетів /rom, перевірка пам'яті перед запуском, вимикач BT-аудіо (26.12.2026): sim — 119/119,
  Knob — сценарії 02 04 05 11 13 15 18 26 27. Лілка — не перевірено. Деталі — docs/dev/07-lua.md, 15-perf-mem.md.
- Cardputer Adv (27.12.2026): усі екрани, HTTPS, пакети, полотно, термінал працюють на пристрої; `tests/regress/soak_lite.py`. Не перевірено: звук на
  слух, SSH, BLE. Спільні виправлення (розкладки 18 -> 2 КБ, втрата рядків при браку пам'яті в Lua, падіння mDNS при вимкненні WiFi) на Knob не прошито.
- Cardputer Adv (28.12.2026): мікрофон (ES8311), датчик руху `imu` (BMI270), JPEG у переглядачі, бібліотека gps без сервісу, купа у flash —
  працюють на пристрої; запис і програвання в `recorder`, пакет `motion` — теж. Не перевірено рукою: «Будити рухом», напрям осей нахилу, кроки; GPS зі справжнім приймачем.
- SSH-клієнт (scp, sftp, RSA, ключі з паролем), пакет `ha` (Home Assistant), база ІЧ-пультів `extra/irdb.zip` (31.12.2026): sim — сценарії 35 44 45;
  Knob — ssh/scp/sftp, база; Cardputer — ssh/scp, `ha` проти вигаданого сервера, підбір пульта за базою. Не перевірено: `ha` зі справжнім HA з пристрою, HTTPS на Cardputer.
- Ощадне меню (об'єкти LVGL лише видимим рядкам) і менша прошивка (Cardputer 4,78 -> 4,20 МБ, Knob 4,38 -> 4,25) (2.01.2027): sim — усі 177 сценаріїв;
  Knob — автотести на пристрої (70) і soak, Cardputer — soak. Знайдено: `scp -r .` на FAT; раз зі ста перезапусків interrupt watchdog під час зупинки WiFi
  (після «ssh stopped», стеку немає, чіп однаково перезапускається) — причину не з'ясовано. Деталі — docs/dev/04-menu.md, 16-cardputer.md. Лілка — не перевірено.
- УВАГА: НЕ перезаписувати файли через PowerShell Get-Content/Set-Content (UTF-8 без BOM читається як cp1252 —
  кракозябри). Правки — Edit або python з encoding=utf-8.
- Симулятор: MSVC розкручує longjmp помилок Lua через кадри з C++-об'єктами (навіть у вкладеному блоці до lua_call) — псує
  купу (так падав os.exit у dofile). У функціях, що кличуть lua_call/lua_error, C++-об'єкти — в окремій noinline-функції
  (`replacePath` у runtime.cpp). На ESP (GCC) longjmp деструктори не кличе. Діагностика sim: падіння друкує стек (PDB, /Zi);
  `NILKA_TRACE_EXIT=1` — винятки/exit зі стеком, `NILKA_HEAPCHECK=1` — HeapValidate на кожне виділення Lua (і CRT-перевірка в Debug).
  Тести симулятора telnet-ом: перед запуском переконатися, що старого nilka_sim нема (інакше два на порту 23 — «обриви»).
- УВАГА: pio може перезаписати `.gitignore` (бачили після додавання lib_deps) — перевіряти `git status`.

## Далі
Актуальне (перевірено 21.12.2026):
- Адаптивний заголовок `ui::Title` — Menu, filepicker, pickNumber, pickColor, TextInput (`ui::dialogTitle`); ask — свідомо ні
  (заголовок — саме питання). Lua-полотно — свого API заголовка немає. На залізі/в sim не перевірено, не зібрано.
- Bluetooth: Зв'язок → Bluetooth = Аудіо (BT-міст) + BLE (перемикач стеку, «Клавіатура» — HID-host `blekbd`); nilka як клавіатура
  для ПК — `rom/apps/pckeyboard` (Зв'язок і Програми; BLE або USB; sim — сценарій 31; Knob + ПК — друк працює).
  Спостерігач/передавач — застосунки, не налаштування. Аудіо й BLE на залізі після перебудови — не перевірено.
- Теки на десктопі (12.2026): меню пункту (У теку — з коренем стола / Нова папка / Перенести; своя тека — Нове ім'я / Прибрати),
  спільного стола немає: пакети кладуть ярлики в `~/desktop/Apps` сеансу. Перетягування на теку — немає.
- Дозволи Lua-застосунків (12.2026): docs/dev/13-users.md, `perm`, Параметри → Застосунки → Дозволи. Ієрархію імен (`net.http`)
  передбачено (`parentName` у perm.cpp), видів поки немає. Пакети: install.lua у пісочниці, сервіси від nilka, root — лише `root = "навіщо"` і згода (docs/dev/10-fs-pkg.md).
- Керування `lilka_enc` (узгодити після тесту на залізі; BOOT не використовувати, подвійного кліку — ні). Є: клік — A, утримання
  500 мс — B, натиснути й крутити — ← →. Треба: у Menu натиснути й праворуч — дія Menu (контекст пункту), ліворуч — список ОС
  (додому / налаштування / знімок); TextInput: натиснути й крутити — ряди; ColorPicker: клік — наступна смуга, після останньої OK;
  Lua `controller` — справжній стан кнопки (ігри; вихід — утримання 2 с): asteroids (клік — старт/постріл, утримання — тяга),
  craters/tracker (клік — режим енкодера: масштаб / ↔ / ↕), climate (клік — наступне поле).
- Прокрутка меню: transform_scale прибрано (ScaledView); буфери рендеру — Розробнику → Буфер екрана 20/30/40
  (типово 40; Knob 12.2026: 64-83 / 55-64 / 48-57 мс/кадр, вільна внутрішня RAM 49 / 38 / 24 КБ). Далі — кеш дуги-індикатора; на Лільці замір не робили.
- Не перевірено на залізі: Settings на Лілці після перегрупування; вхід / «Увійти як…».
- Віджети й Параметри (12.2026, план з 7 етапів — зроблено): `@type app|desklet|applet`, каталоги share/{desklets,applets}
  (файли чи ярлики; пакети — поля `desklets`/`applets`); віджет-рядок (desklet повертає таблицю); ярлики відносні й `ui:NAME`,
  ярлик на теку — тека стола, `.order` — імена файлів; Файли/Термінал/Параметри — звичайні ярлики («Додати…»); Параметри — тека
  стола `/rom/share/settings` (+ /usr), пункти — рядки. Перевірено на Knob: стіл, рядки, повзунок, мова, перемикач, перенесення.
  Не перевірено: Лілка, sim, pkg-пункти Параметрів, тема, «Додати…» на залізі. Скидання з GUI — модальна консоль (TerminalApp від root).
- /rom: (а) gzip у прошивці (~482 -> ~202 КБ) і (в) збірка `NILKA_NO_ROM` (/rom з /flash/.rom через uploadfs) — зроблено
  (12.2026), не зібрано й не перевірено на залізі. (б) довідка — окремий пакет `man` (зроблено 26.12.2026, див. нижче).
- Довідка: кожна команда — свій файл `docs/man/{uk,en}/КОМАНДА.md` (зміни — одразу в обох), теми — `docs/shell` і `docs/en/shell`, Lua — `docs/lua`
  (лише українською). На пристрій їх ставить пакет `man`: `python tools/manpkg.py`, далі `python tools/build.py` у nilka_pkgs. Інші пакети
  кладуть сторінки своїх команд у `man/МОВА/`. У прошивці — сама команда `man`, `help` і `КОМАНДА --help`.
- QWERTY-клавіатура: (1) коди клавіш і Text, (2) Термінал на екрані, (3) BLE HID host — зроблено. Лишилось: (4) USB host
  (IDF usb_host + HID boot): у S3 один USB — у host-режимі немає консолі/прошивки; на VBUS потрібні 5 В (Knob/Лілка, схоже, ні —
  хаб з живленням / Y-кабель; перевірити схеми). (5) Cardputer як плата: ST7789 240x135, клавіатура ADV — TCA8418 (I2C, Fn),
  звичайний — матриця через 74HC138. ПЕРЕВІРИТИ: Stamp-S3A, здається, без PSRAM — тоді потрібен легкий режим ОС.

Зроблено (історія, для довідки):
- Лінуксове в оболонці (12.2026): мова — `shell/script.cpp`, утиліти — `shell/cmd_more.cpp`, /sys /dev, задачі (^Z fg bg
  nohup), кілька telnet-сеансів, who/wall; Lua-команди mosquitto_pub/sub, ntpdate (`timesync::syncNow`, Lua `time.sync`),
  iwlist, ip (`wifi::ipInfo`, Lua `wifi.status`).
- UI-застосунки на Lua (план 12.2026): системні екрани — Lua у /rom/apps (менше C++, правки без прошивки, ті самі
  service/wifi/pkg API, що й командний рядок). Зроблено: крок 0 (ui.Menu — `LMenu` у modules.cpp: пункти живуть у
  скрипті, open() створює MenuApp, черга подій activate/menu/show/closed, обгортка — теж на C (um_* у modules.cpp); MenuApp::add після
  відкриття, remove/clear/select, setOnShow/setOnMenu; ui.pick_number, ui.view_text, ui.require_admin — fn з uid 0,
  /rom — `adminGranted()`, решта — питання «хоче права адміністратора», далі так само; `LuaRunnerApp::launch` — без консолі, таск "lua app", print ->
  журнал, помилка -> notify, повторно той самий шлях не запускає) і (1) About (`rom/apps/about`, C++ видалено).
  (2) Status bar, Sound, сервери Telnet/FTP/Web, Wallpaper — `rom/apps/{statusbar,sound,servers,wallpaper}`, C++ видалено;
  API `lua/settingslua.cpp` (statusbar.widgets/set_mode, feedback.*, wallpaper.get/set — особисті prefs сеансу),
  `Menu.on_tick/interval` (wait(timeout) -> "tick"); Settings відкриває їх `romApp(name)`. Усі rom/apps — `nilka.need_gui()`.
  (3) BT-аудіо, Розширення — `rom/apps/{bluetooth,extension}`, C++ видалено; Lua `btaudio.*`, `m:selected()`.
  (4-7) Services, WiFi, Packages, корінь Settings з усіма підменю — `rom/apps/{services,wifi,packages,settings}`, C++
  (apps/services, wificonfig, packages, settings.cpp) видалено. API: `lua/systemui.cpp` (ui.launch/open/can_open/user_icon,
  brightness/rotation, language/set_language (на місці, `retranslate`), set_theme — rebuild(reopen(), hold) + `LuaRunnerApp::relaunch` того ж скрипта з аргументом; hold — старий екран видно, доки
  скрипт не чекає у верхньому меню: `AppManager::release` з menu_wait, запас 4 с),
  wifi.scan_start/scan_result/hold/saved/last_error/default_hostname, connect(.., wait=false), fs.info/home/set_home,
  sys.manifest/factory_reset, ui.config(script), pick_number preview="brightness", m.settings (markSettings), on_tick можна
  ставити/прибирати під час показу. `_()` у /rom падає на словник ОС (i18n.cpp) — lang/ лише для нового.
  Цілі Lua — 32-бітні (LUA_32BITS, і float 32-біт): розміри > 2 ГБ — числами з комою (fs.info).
  Налаштування застосунку (@config), деталі, скинути стан / стерти дані — `rom/lua/appconfig.lua` (+ `rom/apps/appinfo` для
  C++), apps/luaconfig видалено; демо dial/list/screeninfo видалено.
  Лишились на C++: login/desktop (старт і відновлення), filemanager (пікери), luarunner, textviewer,
  переглядачі й програвачі (швидкодія), usbdrive.
- Лінуксове в CLI (запит 12.2026) — увесь список зроблено: SSH/scp/SFTP, tar/gzip/gunzip/zcat, zip/unzip, backup/restore,
  netstat, traceroute, httpd DIR, screen, cal, bc, sync (no-op: запис на носій — при закритті файлу). Також (12.2026): picocom (rom/bin, Ctrl-A Ctrl-X), man (rom/bin/man.lua; romfs.py і sim/run.ps1
  копіюють docs/hardware.md, docs/shell/*.md і docs/lua/*.md у rom/share/doc — не в git; /rom ~296 КБ), Tab для підкоманд
  (Terminal::complete: правила rom/share/complete/CMD, /usr/share/complete, ~/.config/complete; "КОНТЕКСТ: СЛОВА",
  * ... @commands @services @packages @avail @users @files @dirs; найточніше правило перемагає; sudo/nohup/time — пропуск),
  df -h (без -h — 1К-блоки), ls -h/--color (`Shell::outTty()`).
