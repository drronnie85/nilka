# Файли, монтування, rom, пакети, бекап

> Витяг з `CLAUDE.md` -> «Архітектура». Карта всіх тем — [README](README.md). Перехресні
> посилання «вище/нижче» можуть вести в інший файл теми.

- `nilka::prefs` (`prefs.h`) — рядки/числа «простір/ключ» (ESP: NVS/Preferences, ключ ≤15 символів; sim: `nilka_prefs.txt`).
- `nilka::fs` (`filesystem.h` — НЕ `fs.h`: колізія з `<FS.h>` на Windows) — "/flash" (LittleFS, розділ "spiffs",
  форматується при збої) і "/sd" (FAT через esp_vfs_fat). TF на Knob: SDMMC 4-bit CLK4 CMD3 D0 5 D1 6 D2 42 D3 2
  (схеми V1/V2 однакові; вендорський pincfg.h бреше). Лілка: SDSPI на шині дисплея SPI2, CS 16 (шину ініціалізує дисплей,
  тому fs::begin() — в кінці nilka::begin()). API: list/stat/open/remove/mkdir/rename/info/mountSd, шляхи «пристроєві»,
  `native()` для fopen/LVGL. ESP — POSIX/VFS; sim — std::filesystem у `nilka_fs/{flash,sd}`.
- `services/ftp` — FTP-сервер (порт 21, один клієнт, лише пасивний PASV/EPSV; LIST/NLST/MLSD, RETR+REST, STOR/APPE, DELE,
  MKD/RMD, RNFR/RNTO, SIZE), корінь "/" — flash і sd; prefs "ftp"/enabled; USER/PASS — користувач ОС, після входу таск
  FTP бере його uid (права на файли), кінець сеансу — знову root. Таск 8 КБ (внутрішня —
  пише у flash), буфер 8 КБ у PSRAM. `net::localPort/localIp` — для PASV. Файли — `fs::open` (у sim — UTF-8 імена через _wfopen).
  UI: `rom/share/settings/Apps/Servers` (Lua; тап — увімк/вимк, нижче спільні IP і mDNS). Перевірено ftplib у sim.
- Bind-монтування (`fs::bind/unbind/mounts/roots/isMountPoint/readOnly`, filesystem.cpp): будь-яка папка/файл з /flash чи /sd ->
  будь-який шлях, опційно ro (fs::open з w/a/+, remove, mkdir, rename відмовляють; Lua io.open — ні, бо native()). Таблиця —
  `/etc/fstab` ("SRC DST none bind[,ro]"); `/etc` — вбудований bind на `/sd/etc` (без картки `/flash/etc`, таблиця перечитується
  при зміні стану SD). `real()` — найглибша ціль; `list()` додає цілі, що лежать у
  папці (`addMountPoints`); корені (`fs::roots()`: home, sd, flash, потім цілі в корені — etc, mnt...) — у shell ls, Files, pickFile,
  FTP. `/home` (`fs::HOME`) є завжди (за замовч. `/sd/home`, без картки `/flash/home`), `setHome` = bind. Shell `mount [-r|-o bind,ro] SRC DST`, `umount DST`.
- `/tmp` (`fs::TMP`) — вбудований bind, як /etc: `/sd/tmp` (без картки `/flash/tmp`); кожен том очищується при першому
  зверненні після старту (`prepareTmp` у ensureLoaded). Lua `os.tmpname()`; Lua resolve лишає як є шляхи під `fs::roots()`.
- Лог: `nilka::syslog` (lib, спільний): os::log (і ESP_LOGx через esp_log_set_vprintf) -> кільце 32 КБ PSRAM з часом
  "[  12.345] " + хвіст 3 КБ у RTC_NOINIT (переживає panic/reboot -> `previousBoot()`), `crashReport()` — причина, таск і стек викликів з RTC (`onPanic`, гачок
  `set_arduino_panic_handler`; потрібен `-Wl,--wrap=esp_panic_handler` у platformio.ini) + coredump з flash, коли він записався
  (розділ coredump є в default_16MB, ядро пише ELF; summary + panic reason), `eraseCrash()`. Після старту (кінець startOs, лише ESP) `syslog::setConsole(false)` —
  os::log і ESP_LOGx більше не йдуть у Serial (shell `dmesg -E/-D`, `dmesg -w` — стежити). `/var` — вбудований bind як /tmp,
  не очищується. `services/syslogd` (таск PSRAM-стек; coredump — os::runInternal): старт після падіння / є coredump ->
  /var/log/crash.log + notify; кільце -> /var/log/messages раз на 5 с (flash — 30 с), ротація 256 КБ. Shell `dmesg [-c] [-p]`.
- Пакет `lc` (bin/lc.lua -> /usr/bin, команда `lc [DIR [DIR2]]`, ліва панель — cwd) — Lua Commander: двопанельний mc на term/fs/io (копія/перенос
  рекурсивно, між томами — копія+видалення; перегляд до 256 КБ). Цифри 1-8/0 дублюють F-клавіші. Вивід буферизований:
  свій ANSI (обгортка `term` у скрипті), кадр — одним term.write перед getkey (кожен term.* — окремий пакет telnet).
- «Скинути стан» (appconfig.reset_state: лише ~/appdata/.../state) і «Стерти дані» (clear_data: уся папка appDir —
  state, config, data/, напр. тайли трекера) — пункти є завжди: сторінка пакета, довгий тап на робочому столі, деталі Files.
- `apps/textviewer` — текстові файли (до 64 КБ; `isTextFile` — без NUL, мало керівних), Files відкриває невідоме, якщо текст.
- Файли, корінь: «Домашня» і «Недавні» (`places` пунктів) перед `fs::roots()`. Недавні — `remember()` в openPath: ~/.config/nilka/recent
  (20 шляхів, без /rom /usr /tmp); це екран, а не тека у ФС.
- Файли й pickFile: корені `home/ sd/ flash/`, папки з "/" (як ls -F), заголовок — повний шлях; fs::list — папки першими, за
  іменем без регістру; shell ls — усе разом за іменем (-S розмір, -r навпаки).
- `nilka::prefs::list(ns)/clear(ns)` (ESP — nvs_entry_find; всі наші значення — рядки). shell `prefs list/get/set/rm/reset`.
- `/rom` — вбудовані файли ОС (лише читання): `rom/` -> `tools/romfs.py` (pre-script) -> `src/system/romfs_data.h` (не в git) ->
  `sys::mountRom()` (src/system/romfs.cpp, після nilka::begin) -> `fs::setRom`; ESP: окремий VFS НЕ можна (CONFIG_VFS_MAX_COUNT 8,
  дев'ятий — abort у esp_vfs_lwip_sockets_register, цикл перезапусків), тож real("/rom/x") = "/flash/.rom/x" і проксі /flash
  віддає з rodata (fd 96..111); sim — папка `rom/` з кореня (hostPath). Стиснення: romfs.py пише файл gzip-ом, якщо так менше
  (`RomFile::packed` > 0; ~482 -> ~202 КБ у прошивці), проксі з першим читанням розпаковує його цілком у PSRAM (`RomUnpack` з
  romfs.cpp — `gz::decompress`), close звільняє. У скриптів, що мають байткод, перші `RomFile::head` байтів (коментарі з @name... і перший рядок
  коду — на ньому спиняється readManifest) лежать як є: меню й каталоги читають лише їх, нічого не розпаковуючи. Збірка без вмісту /rom: `NILKA_NO_ROM=1` (оточення) або `-DNILKA_NO_ROM`
  у build_flags — заголовок порожній (`ROM_COUNT` 0), rom/ копіюється в `data/.rom` (не в git), проксі тоді не перехоплює
  `/.rom` і /rom читається з LittleFS (`-t uploadfs`; правки Lua без перепрошивки). Звичайна збірка `data/.rom` прибирає.
  `rom/bin` — перша в PATH (системні Lua-команди: reset pkg service wget curl ping nslookup/host nc hostname wifi ifconfig ext
  top crontab prefs lscpu lshw neofetch less/more md5sum sha256sum cksum base64 hexdump — C++-версії
  видалено, cmd_ext.cpp теж; `help` дописує програми з PATH), `rom/lua` — у package.path одразу після теки скрипта, перед /usr/lib: пакет не підмінить getopt скриптам root.
  На C++ лишились: вбудовані оболонки, screenshot (на платі без PSRAM для стану Lua поруч із застосунком немає місця), файлові/текстові утиліти (ls cp cat grep sort sed awk diff find xargs test...), ps kill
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
- `nilka::crypto` (md5/sha256/crc32/aesCbc/random/hex/base64; ESP mbedtls, sim BCrypt). `net::connectTcp(host, port, timeout, err)`.
- Пакети (`system/pkg/`): `zip.*` — центральний каталог, stored/deflate (lodepng_inflate зі складу LVGL, `LODEPNG_NO_COMPILE_CPP`),
  CRC, файл цілком у PSRAM (до 8 МБ). `pkg.*` — поля install.lua в пісочниці (base без load/dofile + string/table/math,
  title/desc — рядок або {en, uk}), хуки install/upgrade/remove у повному luart-стані з таблицею `pkg` (copy write mkdir desktop
  service read exists files log; upvalue — Installer*). Облік: `/var/lib/pkg/NAME.{info,list,lua}` (list: "f шлях", "d нова
  папка" — лише створені пакетом, при видаленні — якщо порожні, "a app_dir" — removeAll, "s сервіс"). Встановлення —
  `/usr/apps/NAME` (`fs::USR` — вбудований bind як /tmp: /sd/usr, без картки /flash/usr). Оновлення видаляє старі файли — крім записаних і іншим встановленим пакетом (`undo(rec, keep, self)`: файл перейшов до
  нового пакета-залежності) (сервіси зупиняє, повторно оголошені — replace),
  невдале оновлення прибирає пакет повністю. remove — хук, сервіси, файли; purge — `dataDirs` (appDir(script, create=false)).
  Shell `pkg` — Lua `rom/bin/pkg.lua`, Lua `pkg.*`/`desktop.*` (`lua/pkglua.cpp`, C++-об'єкти в userdata з __gc — `box<T>`),
  GUI `rom/apps/packages` (Settings -> Застосунки -> Пакети; Lua, дії блокують екран до кінця; Files: тап на .zip-пакет ->
  `packages.lua install FILE`) — обгортка:
  список репозиторіїв і читання індексу — `rom/lua/pkgrepo.lua` (спільне; `each(fn, want)` — по одному запису), дії GUI — `rom/lua/pkgpage.lua` (`pkg avail` — лише щоб завантажити індекс, `pkg install NAME`, `upgrade`, `update` через
  `Shell::runChild`), zip/remove — ядро pkg::install/remove. Залежності — лише в ядрі: `pkg::parseDep/versionOk/neededBy`
  (Lua `pkg.dep/satisfies/needed_by`), pkg.lua і GUI їх кличуть. RepoApp — «Доступні».
  Безпека (12.2026): install.lua — увесь у пісочниці (`pushSandbox`; хуки ще мають print, _, statusbar.layout/set_layout), ліміт
  інструкцій / часу; `Installer::place` — лише app_dir, /usr/{bin,lib,share}, не чужий файл (`others`) і не вбудована команда;
  `linkOk` — .link лише на свій файл; `mine` — desktop/desklet/applet/service лише зі свого скрипта; сервіс від `service` (інший `user`, крім root, — помилка), root —
  поле `root = "навіщо"` + згода `Options::root` (CLI y/N або --root, GUI — питання з «Ні»). `readNeeds` — усі @permission/@provides
  архіву (`.sh` і не-.lua в bin/ = shell); після хука встановлене звіряється з цим списком. build.py пише permissions і root в індекс.
  Обходи перевірено «поганими» пакетами в sim. `pkg::owner` — без регістру і через /sd/usr (інакше скрипт утік би з `pkg:NAME`).
  Збирання — `tools/mkpkg.py DIR` (NAME-VERSION.zip), приклад `packages/hello`.
  bin/ архіву -> `pkg::binDir()` (/usr/bin; pkg.dirs() — і в хуках), man/ -> `manDir()` (/usr/share/man).
  Копіювання (і `unzip`, `tar -x`, а через unzip — restore) — під `fs::WriteBatch` (lib/nilka/src/sdcache_esp.cpp, свій драйвер диска FAT): дрібні записи збираються в PSRAM (256 КБ, до 2 с) і йдуть
  на SD пачками за зростанням сектора. Без нього fclose дрібного файлу на Knob — ~220 мс (дані, дві FAT, тека — різні місця картки). Пакет man (339 файлів): 108 -> 14 с. Віджети — у app/, поля install.lua `desklets` / `applets`
  (хуки — `pkg.desklet` / `pkg.applet`) пишуть ярлик `ID.link` у `pkg::deskletsDir()` / `appletsDir()` (/usr/share/{desklets,applets}),
  записаний у файли пакета (видалення прибирає).
  Репозиторії (rom/bin/pkg.lua): /etc/pkg/sources.list (немає — https://raw.githubusercontent.com/drronnie85/nilka_pkgs/main),
  BASE/index.lua (лише дані, load з порожнім env; {packages = {{name, version, title, desc, author, depends, file, size, sha256}}}),
  кеш /var/lib/pkg/lists; update/search/install NAME (залежності, sha256 через crypto.sha256, /tmp)/upgrade/sources, source add|rm.
  Репозиторій — ../nilka_pkgs (github drronnie85/nilka_pkgs): packages/NAME/{install.lua, app/|bin/}, `python tools/build.py`
  -> відтворювані pkgs/*.zip + index.lua (фіксовані дати; LF через .gitattributes). Там: asteroids cat climate craters ha lc tracker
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

- `zip::Reader::open(path, err, keep)` — каталог архіву потоком, у пам'яті лише записи, які пропустив `keep`: база пультів (2000 файлів) без PSRAM інакше
  не відкривається. Ним користуються `unzip` і Lua `fs.zip_list` / `fs.unzip`.
- База Flipper-IRDB (CC0): `../nilka_pkgs/tools/irdb.py` -> `extra/irdb.zip` (ВИД/МАРКА/ПУЛЬТ.ir, 1,6 МБ), пакет ir качає її в `/sd/irdb.zip`.
- Архіви й резервні копії: `zip::Writer` (system/pkg/zip.*: deflate lodepng до 1 МБ, крім стиснених; більші — stored потоком з
  дописуванням CRC; і так само, коли на стиснення замало пам'яті; Reader розпаковує все потоком — `gz::inflate`, ~40 КБ), команди `zip`/`unzip` (`shell/cmd_zip.cpp`, ZIP_COMMANDS; unzip — safeName,
  без -o не перезаписує). `rom/bin/{backup,restore}.lua` (root; спільне — rom/lua/backuplib.lua): список файлів складає Lua (без CACHEDIR.TAG — `fs.cache_dir()`,
  bind-монтувань, -x) -> `zip -@`; -k N — ротація; `restore FILE PATH` — без скидання; архів з іншого пристрою (mac) — ssh/ext/host свої; /etc /home /usr /var/lib/pkg + prefs (nilka-backup/
  prefs.lua, info.lua — читаються load з порожнім env); restore = `reset -y` + `unzip -d / ARCH etc home usr var` + prefs.set;
  архів у стираних папках — спершу копія в корінь тому. `/sd/backup`, `/flash/backup` — читає й пише лише root (users.cpp
  SECRET/PROTECTED_REAL). Settings -> Система -> Копія (Створити / Відновити). Перевірено в sim і на Knob (12.2026).
- `/etc/hostname`, `/etc/timezone` — віртуальні (procfs addEtc): окремий віртуальний файл у звичайній папці — `fs::isVirtual`
  дивиться таблицю, `addMountPoints` додає їх у лістинг замість справжніх; значення в NVS. hostname — `network::validHostname`
  (RFC 1123, до 32), timezone — `timesync::resolveZone` (назва / IANA `Zone::id` / POSIX TZ).
