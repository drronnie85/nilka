# Пам'ять, продуктивність, збірка, плати, застосунки

> Витяг з `CLAUDE.md` -> «Архітектура». Карта всіх тем — [README](README.md). Перехресні
> посилання «вище/нижче» можуть вести в інший файл теми.

- Внутрішня RAM (Лілка: старт 241 КБ, ui -77, WiFi -46): LVGL виділяє через `src/system/lvmem.cpp` (LV_STDLIB_CUSTOM ->
  os::reallocLarge, PSRAM) — з CLIB дрібні (<4 КБ) йшли у внутрішню, меню й полотно з'їдали все (на старті Lua лишалось 1-9 КБ,
  TLS падав abort). mbedTLS -> PSRAM (`mbedtls_platform_set_calloc_free` у http_esp). `os::startTask(..., psramStack)` —
  стек у PSRAM (WithCaps), лише для тасків без запису у flash ("lua push"). Лог старту `[mem]` (main.cpp), Lua start/end — RAM/PSRAM. Стеки в PSRAM: input, audio (мікшер), buzzer, "lua push"; btlink — ні (пише NVS). loopTask Arduino видаляється в loop().
  Після WiFi: Лілка 149 КБ (було 109).
  Запас RAM (12.2026): malloc до 64 Б іде у внутрішню, а коли її < 40 КБ — у PSRAM (`__wrap_heap_caps_malloc_default`, os_esp.cpp). Без цього
  `sed` на журналі 262 КБ (тисячі рядків до 64 Б) забирав усю внутрішню: DMA картки без пам'яті, fopen -> abort у syslogd.
  Обгортка — в IRAM і при вимкненому кеші (запис flash) іде в оригінал. Knob, збірка 511: той самий sed 0,8 с, sed | sort 3,3 с, мінімум RAM 33 КБ.
  Після panic вільно стільки ж, як після звичайного перезапуску (107 КБ, збірка 509, 2+2 старти); 84 КБ на 505 більше не відтворюється.
  Діагностика: shell `free` (total/free/min/найбільший блок), `ps` (таски: стек/використано/запас, RAM чи PSRAM; розміри —
  з os::startTask або sdkconfig). Knob після WiFi (12.2026): вільно ~136 КБ, блок 86 КБ; lvgl 16К (викор. 8.6К), esp_timer 8К
  (викор. 0.5К), network/btlink 4К (викор. ~2.3К) — урізати наші стеки нема куди (~2 КБ).
  Flash-проксі: LittleFS змонтовано в "/lfs", на "/flash" — свій VFS (filesystem_esp.cpp, esp_vfs_t з CONTEXT_PTR, ctx не NULL),
  кожна операція — `os::runInternal` (стек поточного таску в PSRAM -> виконати таском "flashio", 4 КБ внутр. (використано ~2.6), prio 3; інакше напряму).
  "flashio" ж і видаляє завершені таски зі стеком у PSRAM (`deletePsramTask`; тимчасовий таск ESP-IDF зі стеком 1 КБ переповнювався — panic).
  Так само prefs (NVS), wifi::setEnabled/connect/disconnect/setTxPower (esp_wifi_init читає NVS), fs::info flash, ESP.getFlashChipSize.
  Тому стеки в PSRAM: telnet, console, lua (luarunner), autorun, wallpaper-Lua, ftp. НЕ в PSRAM: web (OTA пише flash напряму), lvgl,
  network, btlink. Новий код, що звертається до flash повз fs/prefs/wifi, з таску зі стеком у PSRAM — обгорнути в os::runInternal.
  Перевірено на Knob: shell/Lua/FTP над /flash, prefs, wifi off/on, HTTPS у файл, полотно; вільно ~105 КБ (було ~63 з консоллю).
  Резерви на потім (якщо знову впремося в RAM; 12.2026 вільно 112 КБ у спокої, ~103 з telnet):
  (а) стек LVGL 16 -> 12 КБ (використано ~8,7) — +4 КБ. НЕ зроблено (12.2026): 8 КБ колись переповнювались, а розкрутка std::bad_alloc з глибини рендера бере ще; максимум за довгу роботу не знято (soak.py наприкінці перезапускає). У PSRAM — ризиковано: таск викликає esp_lcd/SPI,
      ISR передачі під час запису у flash (кеш вимкнено) не дістане до PSRAM; не пробували.
  (б) своє ядро (`custom_sdkconfig`): ESP_TIMER_TASK_STACK_SIZE 8 -> 4 КБ (використано ~0.5), CONFIG_NVS_ALLOCATE_CACHE_IN_SPIRAM=y,
      стеки sys_evt/ipc — разом ~5-10 КБ. Буфери WiFi — і без свого ядра: `--wrap=esp_wifi_init` (env knob_lite, wifi_esp.cpp). НЕ зроблено (12.2026): pioarduino перезбирає бібліотеки IDF у СПІЛЬНІЙ ~/.platformio/packages, і проєкт без
      custom_sdkconfig (extbridge) перевстановлює їх назад — збірки б'ються (~11 хв щоразу). Лише з окремим `packages_dir` для nilka. IDLE1 — запас лише ~128 Б (CONFIG_FREERTOS_IDLE_TASK_STACKSIZE). Зараз ядро: TRY_ALLOCATE_WIFI_LWIP=y,
      FATFS_ALLOC_PREFER_EXTRAM=y, SPIRAM_MALLOC_ALWAYSINTERNAL=4096 (під час роботи — 64, main.cpp), WiFi useStaticBuffers(false).
  Менше коду в IRAM без свого ядра — ЗРОБЛЕНО (28.12.2026): `tools/iram.py` бере штатний sections.ld і переносить у flash esp_new_jpeg, phy, RMT, ringbuf,
      I2C, LEDC, flash на SPI2/3. Knob +19 КБ купи (`.dram0.dummy` 85 -> 66 КБ), Cardputer +19,5 (318 -> 337,5). Їхні переривання на час запису flash і
      так чекали (sdkconfig без *_IRAM_SAFE). Змінився шаблон ядра — збірка зупиниться з поясненням.
      Далі (28.12.2026): купа (`libheap`, 6,5 КБ), списки GDMA, восьмилінійна flash — теж у flash; Cardputer 337,5 -> 345,9 КБ. `phy_i2c.o` — ЛИШЕ в IRAM:
      нею `esp_restart_noos` сповільнює процесор, коли кеш уже вимкнено, — з flash кожен `reboot` зависав на 1 с і закінчувався сторожовим
      таймером (збірка 650).
  База пакетів читається потоком (`eachRecord`), чужі файли — FNV-64 їхніх шляхів, а не рядки: з пакетом man (340 файлів) установка на Cardputer
      падала на «not enough memory».
  Стек команд: `Opts` (cmdutil.h) — вектор замість `std::string[128]`, -3 КБ на кожну команду. Історія термінала (`Vt::pack`) стиснута: ~50 Б на рядок замість
      ~400; другий екран (?1049) — лише коли програма його просить.
  `os.exec` (Lua): скрипт закінчується, стан Lua звільняється, і лише тоді виконується команда. У рядку з однієї простої команди вона йде через
      `Shell::tail` — після звільнення кадрів попередньої, інакше — вкладено. Так `backup` і `restore` працюють без PSRAM: перелік -> zip/unzip -> другий захід.
  (б2) там само — менше коду в IRAM (у S3 IRAM і DRAM з одного SRAM): WiFi і lwIP уже не в IRAM (у готовому ядрі
      ESP_WIFI_IRAM_OPT, ESP_WIFI_RX_IRAM_OPT, LWIP_IRAM_OPTIMIZATION вимкнено). Knob, збірка 530: IRAM 103 КБ, з них контролер BLE
      (`r_*`) ~18, драйвери flash/SPI ~12, купа (tlsf, heap) ~5. Оцінка за розміром символів, не перевірено: BLE у flash — до ~20 КБ (ризик:
      з'єднання під час запису flash), купа (CONFIG_HEAP_PLACE_FUNCTION_INTO_FLASH) — ~5.
  (б3) там само — CONFIG_SPIRAM_XIP_FROM_PSRAM: код прошивки в PSRAM (кілька МБ), кеш не вимикається на час запису flash — можливо, менше
      ривків; ціна — навантаження на PSRAM, де й буфери екрана. Не пробували. Пробувати все це — окремим env, зі своїм `packages_dir`.
  Своє ядро для Cardputer — ЗРОБЛЕНО (29.12.2026), `tools/core.ps1`: +19,7 КБ, деталі й пастки — 16-cardputer.md.
  Своє ядро для Knob — ЗРОБЛЕНО (30.12.2026), env `knob_core`, `tools/core.ps1 knob_core`, налаштування `tools/sdkconfig.knob_core`: контролер BLE у flash,
      без coredump у flash, стек esp_timer 4 КБ, кеш NVS у PSRAM. Збірка 704 (готове ядро) / 726 (своє), на пристрої (меню, Lua, HTTPS — на 715, та сама решта ядра):
      вільно після старту 136,5 / 166 КБ, найбільший блок 86 / 120 КБ; IRAM (text) 74,1 / 54,3 КБ; з увімкненим BLE — 101 / 134 КБ, блок 49 / 82; меню 59 / 55 мс на кадр (під час запису у flash 61 / 55);
      Lua: рядки 3,7 / 2,9 с, прості цикли 1,31 / 1,40 с (розкладка коду в кеші, коливається між збірками); HTTPS 2,7 / 2,1 с.
      Ціна: поки у flash безперервно пишуть, BLE чує ~60 % реклами проти ~90 % на готовому ядрі (без запису — однаково): його код чекає кінця запису.
      Клавіатуру BLE і з'єднання з комп'ютером на своєму ядрі не перевірено.
      ПАСТКИ. `CONFIG_BT_CTRL_RUN_IN_FLASH_ONLY` — це й інша закрита бібліотека (`libbtdm_app_flash.a`), якої pioarduino не підставляє: BLE не стартував
      (esp_bt_controller_init -11). Її й порожній rom.bt_funcs.ld підкладає `tools/core_flags.py`.
      `CONFIG_SPI_FLASH_ROM_IMPL` на платі з PSRAM НЕ ВМИКАТИ: `spi_flash_phys2cache` у ROM ESP32-S3 бере 14 молодших бітів запису MMU і губить
      ознаку PSRAM (біт 15), тож запис у сторінку flash N (64 КБ) викидає з кешу ще не записані дані сторінки PSRAM N. NVS — сторінка 0: на старті
      падав nvs::Page (LoadProhibited), і так по колу. Без PSRAM (Cardputer) це безпечно.
      Перебудоване ядро береться із загального esp32s3/sdkconfig, а не з qio_opi, з яким зібрано готове: PSRAM до старту, динамічні буфери WiFi, вікно
      приймання 6 і OOSEQ 4 треба задати явно. Розділи — `tools/partitions_16MB.csv` (копія default_16MB.csv: збирач ядра шукає файл лише в проєкті).
  (в) рендер LVGL у PSRAM + малі DMA-буфери передачі (~20 КБ на Knob, повільніші анімації).
  (г) таск "audio feed" (12 КБ внутр., лише поки грає) — стек у PSRAM: декодування MP3 повільніше (перевірити на хрипи).
- Брак пам'яті (`system/memguard.*`, 12.2026): перед запуском Lua — застосунок (RAM 20 КБ, блок 8, PSRAM 300), сервіс (16/6/200), команда (10/4/150);
  менше — спершу `http::closeIdle()`, потім відмова «бракує пам'яті» і рядок `[mem] ... not started` у журналі. Сервіс — `failed` (restart= діє).
  Застосунок (`LuaRunnerApp::launch`) спершу чекає до 2,5 с: попередній екран і скрипт рядка, що нас відкрив, ще закриваються; у полегшеній
  збірці рядки стола на цей час віддають свій стан Lua (`deskwidgets::pause`).
  Там само рядки стола рахуються по одному, кожен у своєму стані Lua (разом було до 70 КБ), і таск закривається, щойно значення показано; знову — `Host::touch` (стіл
  показали, повзунок, зміна складу). `interval` рядка там не діє. Одночасно — лише один такий таск.
  Тека стола, схована під відкритим з неї екраном, за 350 мс віддає пункти (`DesktopApp::sleep`, 10-15 КБ), `onShow` будує їх знову. Зміна теми (`AppManager::rebuild`, hold): без PSRAM старі екрани видаляються до побудови нових, теки під верхньою створюються сонними (`reopen`) — разом вони не вміщались, LVGL падав.
  Рядок з `open = app(NAME)` (setting.lua) стіл відкриває одразу (`RowState::launch`), без проміжного скрипта — на всіх платах.
  sim: команда сценарію `ram RAM PSRAM` (КБ; 0 0 — як завжди) вдає брак. На Knob перевірено справжнім: PSRAM 199 КБ — відмова, звільнили — запускається.
- Пам'ять скінчилась посеред роботи (`lib/nilka/src/oom.*`, 12.2026) — відмова однієї дії, не перезапуск:
  - `os::survive("що", fn)` ловить `std::bad_alloc` (і `system_error` — м'ютекс не створився): рядок `[mem] що: out of memory, gave up`. Стоїть
    у кожному таску (`startTask`), команді оболонки («sh: out of memory», код 126; сеанс живе), циклах сервісів, `ui::post`. Новий
    довгий цикл сервісу — тіло теж у `survive`, інакше таск завершиться. Під м'ютексом, де щось виділяється, — `lock_guard`, не lock()/unlock().
  - Виняток не має летіти крізь функції C. `tools/opt_flags.py` збирає копії ldo.c, lv_event/timer/async/anim.c із викликами через
    `nilka_guard_*` (`src/system/guard.cpp`): для Lua це помилка «not enough memory» (видна pcall), для LVGL — обірваний обробник. Оновили
    бібліотеку, і виклик змінився — збірка зупиниться з поясненням. Поза lua_pcall — `lua_atpanic` кидає bad_alloc (Lua — з -fexceptions).
  - Запас: `guardMemory` (8 КБ) — на сам об'єкт винятку (аварійного пулу в ядрі немає). LVGL (`lvmem.cpp`, 32 КБ): бракує на дрібне — віддає
    запас, а після кадру `freeMemory` закриває застосунки до столу. Немає й запасу — `abort()` (типове while(1) під замком вішало все).
  - Межі: Lua не бере останні 256 КБ PSRAM (без PSRAM — 8 КБ RAM; `os::roomForScript`), malloc від 16 КБ — останні 64 КБ.
  - Перевірено на Knob: PSRAM до 5-90 КБ — команди, консоль, екрани відмовляють і далі працюють. sim: `oom КБ` — new від такого
    розміру відмовляє (0 — як завжди), сценарій 28.
- BT-аудіо вимкнено (`btaudio.set_enabled(false)`) — +4,6 КБ внутрішньої RAM (Knob).
- Мови UI (`system/i18n.*`): `ui::tr("English")` — gettext-подібно, таблиця UK у i18n.cpp (нема — англійський рядок);
  `trPair(name, value)` для "назва\tзначення". prefs "ui"/"lang". Settings -> System -> Language: вибір -> `AppManager::rebuild({...})`
  (заміна всього стеку без анімації; showNow — lv_screen_load, бо screen_load_anim перемикає із затримкою).
- Пам'ять: telnet-таск (24 КБ) живе лише коли telnet увімкнено, "audio feed" (12 КБ) — лише поки є потоки (+3 с).
  Гучність (feedback) зберігається в NVS із затримкою 1 с — запис на кожен клац енкодера рвав звук. Статусбар: пам'ять — «RAM / PSRAM» в одному віджеті (за замовч. mem = value, PSRAM off); Bluetooth (синій — колонка).
- Зображення: `system/imagecodec.*` — `ui::image::decode(data, n, Sink)` BMP/PNG/JPEG блоками RGBA (Sink::begin/block), `size()`,
  `readFile()`. PNG/JPEG — lodepng і TJpgDec зі складу LVGL (`LV_USE_LODEPNG/TJPGD` у lv_conf, викликаються напряму):
  lodepng LVGL повертає `lv_draw_buf_t*` (байти RGBA, stride), TJpgDec LVGL віддає BGR; progressive JPEG — ні; PNG до ~3 Мп.
  Lua `image.load` і MadPlayer.
- `nilka::sys::info()` (`sysinfo.h`) — причина скидання (`resetReason()`, у лозі старту і About → Board), чип, ядра/МГц, flash/PSRAM, вільна RAM, MAC; `NILKA_BOARD_TITLE` у boards/*.h.
- Корінь стеку — робочий стіл (`apps/desktop`, 12.2026; окремого лаунчера немає): одним списком картки-віджети, рядки, теки, ярлики.
  Усе — файли в `~/desktop`; вбудованого й спільного немає. Поки `~/desktop` немає (новий користувач,
  «Скинути стіл», без SD) — показується типовий `/rom/share/desktop` (`users::desktop()`; там `clock.lua.link`, `Files.link`
  `ui:files`, `Terminal.link` `ui:terminal`, `Settings.link` `/rom/share/settings`, `.order`). Перша зміна — меню пункту/теки
  (`DesktopApp::makeOwn`), `desktop.add/remove` — копіює його в `~/desktop` (`users::desktop(true)`), далі
  змінюється лише копія. «Скинути стіл» (меню кореня) — `users::resetDesktop()`: прибрати `~/desktop`. Lua з `@type desklet`
  (файл чи ярлик, будь-де) — віджет: малює сам (є `nilka.draw`) — картка, повернув таблицю — рядок (`deskwidgets::known` — що
  відомо після першого запуску; доти — здогад за текстом). Ярлик: ціль абсолютна, відносна (від теки ярлика, `fs::readLink`
  повертає абсолютну) або `ui:NAME` (`system/uiopen.h` — той самий реєстр, що Lua `ui.open`). Ярлик на теку — тека стола
  (`DesktopApp("/повний/шлях")`; `/rom/X` доповнює `/usr/X`; не можна писати — лише Перенести, копія ярлика «У теку»).
  Порядок — `.order`: імена файлів теки або повні шляхи (/usr), `---` — риска, `--- Текст` (`en=.. | uk=..`) —
  підзаголовок (`Kind::Separator`; без видимих пунктів після нього не показується; saveOrder лишає сховане на місці), `*` — місце для невказаного, за абеткою (`Item::rest`; перенесли щось усередину — saveOrder пише поіменно).
  Назва теки — `.name` у ній (`uk=`, `en=`; `folderName`: поточна мова -> англійська -> ім'я папки), іконка — `.icon`. Тека лише для читання — `~/.config/desktop/order/<шлях>`.
  Перенесення ярлика в теку переписує ціль абсолютною. Зміни бачить через `users::desktopSerial()`. «Нова папка» й «Додати…»
  (групи: віджети з `share/desklets`, застосунки `/usr/apps`, Ярлик — Файл…/Тека… через `ui::pickFile/pickFolder`,
  Система — Файли/Термінал/USB/Параметри) — низ меню будь-якого пункту (довгий тап /
  Start; у теці — і на «< Back»): створюють у поточній теці.
  Теки (12.2026): справжня папка (не ярлик) у `~/desktop` — `Kind::Folder`; тап —
  `DesktopApp(шлях)` — теки будь-якої глибини (`Games/Shooters`, у теці — і віджети, і ярлики, і теки; свій `.order` на кожному рівні; без вбудованого; теку
  прибрали — тап по ній: «Not found» і перебудова; прибрали, поки були глибше — лишається порожня з «назад»: close() посеред
  анімації показу лишає старий екран). Пункт -> «У теку» (корінь стола першим, наявна або «Нова папка»); тека ->
  Перенести; лише своя (не /rom, /usr) — У теку, Нове ім'я (ключ у .order переписується) / Прибрати (вміст — на рівень вище, зайняте ім'я
  лишається в теці). Ярлик з /rom чи /usr — копія. Перетягування на теку — немає.
- Жест «налаштування» -> швидка панель (`rom/apps/quick`: яскравість, гучність, WiFi, колонка, «Не гасити» (`screensaver.keep_on`), тема) -> «Усі
  параметри» (`ui.open("desktop", "/rom/share/settings")` — тека стола, позначена markSettings; `apps/settings` — лише `launchSettings()`). Розділи: Застосунки
  (Пакети, Сервіси — без wifi/ssh/telnet/ftp/web, Сервери), Зв'язок (WiFi, BLE), Екран і звук (Вигляд, Додатково, Звук), Пристрій
  (Керування, GPIO, Сховище, Копія й скидання, Про пристрій з журналом). Шляхи «Settings -> …» нижче — подекуди старі.
  Параметри — тека стола (12.2026): `/rom/share/settings` + `/usr/share/settings` (пакети, `settings/` архіву), розділи — теки з
  англійськими іменами, назва на екрані — лише з `.name` (словник ОС — ні), `NAME.link` — застосунок, `NAME.lua` — віджет-рядок (`@type desklet`, `require "setting"` —
  rom/lua/setting.lua: app/admin/onoff/size_text/server/repo_has/info). Зміна теми — `AppManager::rebuild(DesktopApp::reopen())`
  (ті самі теки й вибір) + повторний запуск скрипта пункту. Зміна мови — на місці: `AppManager::retranslate()` ->
  `App::onLanguage` (стіл: підписи одразу, рядки перезапускає `Host::restart` у фоні; чужі меню нижче верхнього закриваються).
  Кожен рядок відкритої теки тримає свій Lua-стан (з `/rom/share` — один спільний на теку).
  Екрани зі сталим набором пунктів — теж теки: Device/{About,Storage}, Apps/Servers, Screen & sound/Screensaver; великі
  сторінки лишаються в rom/apps з аргументом (`about program|board`, `sound sounds|microphone`). Екрани, де пункти залежать від стану (WiFi, пакети, шпалери, статусбар…), — застосунки.
  Скидання, копія й відновлення з GUI — Lua `ui.console(cmd)` -> модальна консоль `TerminalApp(cmd, "root")` з `-v` (Back/додому/
  налаштування — ні; команда скінчилась без перезапуску — сеанс завершено, журнал лишається до натискання). Перезапуск — `backuplib.reboot`: напис і 5 с.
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
- Watchdog idle-таску ядра 0 — 30 с (main.cpp): 5 с спрацьовували, коли кілька тасків разом (шпалери + сервіс + встановлення пакета) забирали
  ядро. Віджети статусбару: fill_rect без заокруглення (і напівпрозорий) — напряму в буфер, решта — через ui::Lock (кожен виклик чекає рендер).
- `tools/asm_flags.py` — middleware, що виключає ARM-асемблер LVGL (`lvgl/**/*.S`, neon/helium) зі збірки:
  на Xtensa він не потрібен, а асемблер падає на typedef із C-заголовків.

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
  `man` (12.2026): у прошивці лише `rom/bin/man.lua`, сторінки — пакети, `/usr/share/man/МОВА/`. Розділ 1 — `КОМАНДА.md` (вбудовані команди —
  `docs/man/{uk,en}`, свої — папка `man/` будь-якого пакета: nano, lc), 3 — `lua/` (docs/lua), 7 — `guide/` (docs/shell, hardware.md); у 3 і 7 —
  пошук рядків таблиць і заголовків `##`. Пакет `man` збирає `tools/manpkg.py` -> ../nilka_pkgs/packages/man (версію піднімає сам), далі
  `tools/build.py` там. НОВА чи ЗМІНЕНА команда — одразу docs/man/uk і docs/man/en (перший рядок під заголовком — короткий опис для `man -k`,
  сторінка «Те саме, що [x](x.md)» веде на x); таблиця в docs/shell — лише назва й посилання. Стежить сценарій 30_man.
- Версія: `tools/build_number.py` (pre-script) при справжній збірці (не при індексації IDE) збільшує `tools/build_number.txt`
  і пише `src/system/build_info.h` (у .gitignore) -> `nilkaVersion()` = "РРРР.ММ.ДД.N" (`system/version.cpp`), `nilkaCompiler()`.
  About -> Program, `uname`, банер оболонки, `sys.version()`. extbridge — той самий скрипт, свій лічильник
  (`extbridge/tools/build_number.txt`) і заголовок (`custom_build_info`); видно в словнику `fw=`: Розширення -> Версія, `ext`.
- Залізо: `sys::has/satisfies/missing/capabilities` (`system/caps.*`; screen round touch encoder keys audio buzzer vibro btaudio
  wifi sd psram uart|serial ext, "a|b" — будь-що), Lua `sys.has/capabilities`. Пакети: `requires = {...}` в install.lua
  (`pkg::Info::needs` — слово requires зарезервоване в C++20; .info "requires="), pkg::install відмовляє без force; pkg.lua
  перевіряє до завантаження, search `[-]`, info «Requires». `nilka.gui` (Context::gui: luarunner і шпалери — true) і `nilka.need_gui()` (прелюдія: не з екрана — stderr + exit 1) — застосунок сам вирішує; rom/apps і графічні пакети кличуть need_gui. Маніфест `-- @requires` (`Manifest::needs/runnable`): робочий
  стіл ховає, Files (`runLua`) питає «Запустити все одно?», aboutRows — «Треба» / «Немає».
- Ярлики пакетів (`pkg.desktop`, поле `desktop`) — у `~/desktop/Apps` сеансу (`Installer::desktop`), у `.list` не записуються; видалення пакета,
  невдале встановлення, оновлення — `dropLinks`: ярлики на зниклі файли пакета з усіх столів. Імена користувачів
  public/shared/nobody/daemon/bin/sys/... зарезервовані (validName). ярлики `.link` (`fs::isLink/readLink/makeLink`; свій — «Додати…» → Ярлик);
  Menu — прибрати (ask). `FileManagerApp::openPath(path)` — спільне відкриття (папка/lua/медіа з сусідами/текст/.link -> ціль).
- `lilka_enc` (`boards/lilka_encoder.h` поверх lilka_v2.h; без звуку/баззера/вібро, панель без інверсії — `NILKA_LCD_INVERT` 0; LILKA_ENCODER у Keira, ../keira) — Лілка з екраном 320x240 (без зсувів) і
  енкодером замість кнопок: `NILKA_ENC_QUADRATURE` (A 6, B 5, табличний декодер, крок — повний період), `NILKA_ENC_BTN` 4 ->
  події кнопок у input.cpp: клік — A (на відпусканні), утримання 500 мс — B, натиснути й крутити — ← →; KeyUp через 40 мс.
  HAS_KEYS = 0. Sim: `nilka_sim_lilka_enc`, Z/Enter — кнопка, сценарій `btn 1|0`. Menu/Home/Settings з неї поки недосяжні. TextInput:
  обертання йде по всій клавіатурі підряд. На залізі НЕ перевірено.
- `tdeck` (12.2026, `boards/tdeck.h`; LilyGO T-Deck Plus, 433 МГц) — за документацією, на залізі НЕ перевірено. HAS_KEYS/ENCODER = 0: клавіатура
  (`tdeck_kbd.*`) і трекбол (`trackball.*`) — джерела `nilka::kbd`, тож стрілки/Enter/Backspace стають кнопками в `ui.cpp fromKeyboard`.
  Клавіатура — сирий режим 0x03 (матриця 5x7), без нього — ASCII. Тач `touch_gt911.cpp`; `NILKA_LCD_BL_STEPS` — підсвітка імпульсами;
  `NILKA_POWER_SHARED` — живлення не вимикати з екраном; `NILKA_LCD_IDLE_CS` — CS сусідів по шині. GPS — Lua `serial` без пінів.
  LoRa SX1262 — Lua-пакет `sx1262` через піни `LORA_*` (спільна шина — docs/dev/14-ext.md). Немає: мікрофони ES7210. Підібрати на пристрої: `NILKA_BALL_PULSES`, поворот тачу, інверсія, дільник батареї
  (Meshtastic множить на 2.11). Sim: `nilka_sim_tdeck` — клавіатура ПК як фізична, миша — дотик.
- Шрифти теми (`system/themefont.*`, theme.lua `fonts = {[14] = "x.fnt", ...}`): формат NFNT v1 (bpp 1/4), робить `tools/mkfont.py` (TTF/BDF/
  u8g2); чого немає — Montserrat. Увесь UI бере `ui::theme::font(N)`, Lua-полотна застосунків — Montserrat, віджети статусбару — шрифт теми.
- Віджети робочого столу (12.2026): `luart::Widget` (system/lua/widget.*) — спільний хост Lua-віджета (кадр, ліміт, повтор, @config, `tap()`,
  рядок: `change(v)`, `refresh()`) для статусбару й столу; `listWidgets(kind)` — каталоги share/{desklets,applets} (файли, NAME/NAME.lua,
  ярлики; лише свій `@type`). Рядок: скрипт повернув таблицю -> `nilka.row`, прелюдія `row_frame` кладе стан у `nilka._row`
  (`luart::rowState`); запуск як програми — `row_open`. `apps/desktop/deskwidgets.*` — таск "widgets" (24 КБ PSRAM) живе, поки
  відкрито робочий стіл, і рахує, лише поки той видно (знову видно — рядки заново; після open — ще раз за 0,4 / 1,5 / 4 с). Кожен
  рядок — свій Lua-стан (тека Пристрій — ~9 станів, ~15 КБ внутрішньої RAM). Картка — `Menu::addCard/setCardImage`.
  Пакети: поля `desklets` / `applets` install.lua -> ярлики в /usr/share/{desklets,applets}. Lua `screensaver.wake(sec)` -> `screensaver::interrupt`.
- SD: драйвер гнав буфери з PSRAM по сектору — `unaligned_multi_block_rw_max_chunk_size` = 16 + setvbuf 8 КБ (fs::open, Lua io.open): вдвічі швидше.
  Таск, що вживає float, ESP32-S3 прив'язує до ядра, де він зараз, — знімок екрана поруч з відео голодував на ядрі 1: таск "shot" — на ядрі 0.
  Хеш файлів — потоковий `crypto.hash` (rom/lua/hashsum.lua).
- Витоки (12.2026): вільна PSRAM «пиляє» на ~100 КБ — це сміття Lua-станів (gps, віджети), тому дивитись на піки за багато кіл або міряти
  без них (`soak.py --leak`). `lv_obj_update_layout` шле SIZE_CHANGED зсередини: обробник, що сам кличе розкладку, виконується вкладено —
  спершу розкладка, потім звільняти й створювати своє (`Title::layoutArc`).
- Відкриття екранів (Knob, 12.2026, збірка 506): вміст є за 0,7-1,3 с від `ui.launch` (packages, sound, statusbar — найдовші), прокрутка
  24-52 мс/кадр, перегляд тексту 76. У спокої йдуть кадри по 5-8 мс (статусбар) — у замірах «до останнього кадру» їх відкидати.
- Стек IDLE (31.12.2026): у готовому ядрі Arduino — 1024 Б, з них вільно лишалось 260: IDLE прибирає завершені таски, і переривання в ту мить
  переповнювало стек («Unhandled debug exception», task IDLE0 — раз на Cardputer). У своїх ядрах (`tools/sdkconfig.*`) — 1536.
