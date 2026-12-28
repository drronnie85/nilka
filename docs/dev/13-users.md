# Користувачі, вхід, права, безпека

> Витяг з `CLAUDE.md` -> «Архітектура». Карта всіх тем — [README](README.md). Перехресні
> посилання «вище/нижче» можуть вести в інший файл теми.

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
  kill/killall — `procs::mayKill`. GUI (LVGL) — root; luarunner і Lua-шпалери — `users::becomeSession()`; сервіси — `user=`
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
  `usermod -L/-U`.
- Системний `service` (uid 900, `/var/lib/service`, 12.2026): сервіси пакетів. `loadFiles` додає його завжди, рядок у /etc/passwd не змінить;
  без пароля й sudo, `isSystem` — не показувати серед людей. Спільний скрипт (`svc::common`: exec сервісу з user=service) —
  `luart::appDir` дає /var/lib/service/appdata/..., дозволи пакета — service.conf (`ownerOf` у perm.cpp). Доступ туди: `users::servicePath` у
  mayRead/mayWrite — root, сам service або застосунок у своїй теці (`perm::ownDir`); для решти застосунків `rule()` — Never. Config міняє
  `users::isAdmin` (`mayChangeConfig`), інакше Lua — через ui.require_admin; «Запам'ятати» без sudo — лише до закриття.
  Невідомий `user=` — сервіс не стартує (Failed), root ніколи не підставляється. Екранні таски — `users::becomeSession()`: сеанс, а немає — service.
  userdel: не того, хто в інтерфейсі; автовхідного — автовхід "".
- Аудит безпеки (12.2026) — виправлено: Lua без `debug` (знімав обгортки getupvalue), `harden` у runtime.cpp (на C++, після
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

- Дозволи застосунків (12.2026, `system/perm.*`, Lua — `lua/permlua.cpp`): Lua-файл поза /rom, запущений не від root, — застосунок
  з міткою таску `os::appTag()` (0 — без обмежень). Мітку дає `identify()` у `runFile` (`perm::begin` -> `perm::end` після lua_close);
  далі її успадковують startTask, runInternal, http worker, io.popen — тож і дочірні команди. Спільні служби, які застосунок міг
  би запустити першим (аудіо, BLE, ext, статусбар...), стартують під `os::NoAppTag`. Сервіси (`svc`) — теж. Один таск може вести кілька скриптів (хост
  віджетів) — мітку ставить RAII `Tagged` на кожен вхід у Lua. ui.launch — нова мітка (`LuaRun::task` скидає), чужі /rom/apps —
  лише без аргументів.
  Хто: `pkg:NAME` або шлях + sha256 (змінений скрипт питає знову). Папка для розробки (`perm dev`,
  розділ `[dev:DIR]` у conf): версія скрипта — `DEV` замість sha256 (`versionOf`, `fits`); прибрали папку — відповіді звідти недійсні. Відповіді — /etc/permissions/USER.conf (пише лише
  root/ядро), без «Запам'ятати» — у записі запуску. Пакет отримує лише оголошене (`@permission` усіх його скриптів), решта — Deny.
  Файли — у хуку ФС: `users::accessHook` -> `perm::mayAccess` -> `rule()`: Allow (своя папка, appdata, /tmp, /usr, /rom, видане
  `perm::grant`), Files (потрібен дозвіл; /etc і /var на читання — теж,
  тому ядро читає їх для застосунку під `os::NoAppTag`), Never (~/.ssh, ~/.config, ~/bin, .profile, чужі appdata, запис .lua/.sh/.link поза
  своїм). `*` — повна довіра (лише з perm/Параметрів). Питає `resolve()` через `permitPath`; саме хук ніколи не питає.
  Види: вбудовані (`BUILTIN`) + `@provides` встановлених пакетів (`packageKinds`: скан скриптів, кеш до packagesChanged / зміни
  мови); конфлікт імен відхиляє pkg::install (`canProvide`), видалення пакета стирає відповіді на його дозволи. Захищено лише стан
  сервісу (`mayKnow` у modules.cpp). Слово `config` у @provides відкриває з цим дозволом і налаштування того скрипта, лише читати
  (`mayReadConfig` у manifest.cpp): так бібліотека gps знає піни приймача. І UART на пінах із цих
  налаштувань (`lentPins`, `lentUart` в extlua.cpp): read / write — лише свій порт. Тож програмі досить дозволу `gps`, без `pins`.
  Функції — обгортки `guard()` в openPerm (після всіх модулів); новий модуль із чутливим — додати туди. http — у comm.cpp.
  Обхід через власні сервіси пристрою (telnet/ftp/web на localhost) закрито: `net::ownAddress` у connectTcp і http.
  Питання: на екрані `askOnScreen` (AskApp system: 500 мс не приймає відповідь, вибрано «Ні»), у терміналі — рядком; сервіс,
  віджет, конвеєр — `firstNotice`: повідомлення раз за запуск. su/sudo/screen із застосунку — відмова.
  Перевірка новим кодом: `perm::restricted()`; системна дія від імені застосунку — під `os::NoAppTag`.

- Екран і термінал (`Context::screen`, Lua `nilka.screen`): право показувати на екрані — gui (luarunner, шпалери), сервіс
  `screen=yes` (svc Unit/AddOptions/Info, `service add -s`, Lua opts.screen), `lua --screen` (root). Без нього `needScreen`
  (runtime.cpp) у C: полотно (display.cpp canvas()), ui.Menu (menu_new), statusbar.add, усі ui-діалоги — помилка; а
  `tui.cpp` (openTextUi, після openKeira) заміняє ui.alert/ask/input/menu/pick_*/view_text/notify/require_admin/config
  текстовими (term.readline/getpass; є Context::readByte) або nil + sys.log (немає термінала). Сервіс зі screen — "[ім'я] "
  у заголовках. ui.config без екрана — appconfig.edit_text. ui.launch/open — screen або root (`needScreenOrRoot`).
  `nilka.need_gui()` лишився як рання перевірка (за nilka.screen).
- Чужий екран: `users::maySeeScreen(uid)` — root, хто має sudo, або користувач сеансу; перевіряють `ui::screenshot()` і `/screenshot.png` вебсервера.
