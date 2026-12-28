# Оболонка: команди, мова, термінал, задачі

> Витяг з `CLAUDE.md` -> «Архітектура». Карта всіх тем — [README](README.md). Перехресні
> посилання «вище/нижче» можуть вести в інший файл теми.

- `src/system/shell/` — busybox-подібна оболонка, незалежна від транспорту (`shell::Output` + `Shell::exec(line)`):
  віртуальний корінь "/" з /flash, /sd; `> >>`; лапки. Аплети: `commands.cpp` (COMMANDS) + cmd_text/cmd_proc/cmd_net (див. нижче).
- Shell-скрипти: `sh FILE [ARG]` (підоболонка — cd не виходить назовні), `. FILE` / `source`; `x.sh`, `./x.sh`, `x.lua` —
  запуск напряму. Коментарі #, #!, `$0..$9 $# $@`, `\$`; exit завершує лише скрипт; ^C перериває; вкладеність до 8; рекурсія функцій і `$( )` — до 64 рівнів або доки у стеку є `STACK_RESERVE` (`Shell::stackLow`, `os::stackLeft`).
- Задачі термінала (Terminal): кожна команда — таск "cmd" (`shell::STACK`, 48 КБ PSRAM, jobTask) зі своєю `shared_ptr<Shell>`; таск сеансу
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
  `services/serialconsole` — таск "console watch" (3 КБ PSRAM) чекає байт у Serial (`os::consoleAvailable/Read/Write`) і запускає
  "console" (24 КБ) з Terminal без пароля; 15 хв — закривається. Команди: uname -a/-s/-n/-r/-v/-m, lscpu, lshw, neofetch,
  usbdrive (відкриває UsbDriveApp через ui::post).
- Мова (12.2026, звірено з bash — `tests/regress/shell_cases.txt`): `( ... )` — `Node::Sub`, `( )` і `$( )` виконує `Shell::runSub` (cwd, env,
  params, traps, set -exu, quit — назад); у конвеєрі стадію з `(` впізнає runSimple. Присвоєння на початку команди (`assignment`, `wordEnd`) розбирається
  до `split`: значення не ділиться на слова; `X=1 cmd` — env на час команди. `badExpand` — set -u і `${X:?}` не дають виконати команду. `! cmd` — `Node::negate`.
- Регулярні вирази grep/sed/awk — `regex.{h,cpp}` (Pike VM: без повернень назад, найлівіший і найдовший збіг, групи 1..9). Не заводити своїх.
- Shell: `env` (HOME PATH USER SHELL; PWD = cwd), `$NAME`/`${NAME}` (expand до split; не в '...'), `NAME=V`, export/unset/
  env/which; не вбудована команда — `Shell::which` по PATH (`Shell::defaultPath` = /rom/bin:/usr/bin:$HOME/bin — вбудовані перші, свої останні; become/sudo/su ставлять PATH заново;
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
- Оболонка як у Linux (shell.cpp): `runList` (`;` `&&` `||` `&` поза лапками, `#`) -> `runPipeline` (`|`, стадії по черзі через
  StringOutput, до 4 МБ) -> `runSimple` (`> >> < 2> 2>> 2>&1`, `/dev/null` — NullOutput). Команди: `sh.o()` — вивід, `sh.fail()`/`err()` —
  помилки в термінал (`term()`) або `2>`, ставлять `status` ($?; 127 — немає команди); `sh.in` — stdin (nullptr — нема), `piped`,
  `cmdName`, `runLine` (xargs/find -exec), `readLine`. Таблиці команд: commands.cpp COMMANDS + `TEXT_/PROC_/NET_COMMANDS` з
  cmd_text.cpp (cat head tail wc grep sort uniq cut tr tee xargs find seq basename dirname test read; власний міні-regex),
  cmd_proc.cpp (ps top jobs kill killall crontab), cmd_net.cpp (curl ping nslookup nc hostname date); хелпери —
  cmdutil.h (parseOpts, Input). `&` -> `shell::jobs::start` (таск "job" `shell::STACK`, своя Shell, вивід у syslog).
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
- Оболонка: tar/gzip/gunzip/zcat (`cmd_tar.cpp`, потоковий deflate — `gzstream.*`), `cp -r`, кілька джерел у cp/mv; Lua — netstat traceroute httpd
  cal bc sync (API `net.trace`, `net.connections`). `screen` (`cmd_screen.cpp`: таск з Terminal, кільце 16 КБ, до 4; клієнт —
  `Shell::rawKeys/readRaw`; Ctrl-A d/k/a). ^C у Lua: скрипт, що перехопив "interrupted" pcall-ом, має 1 с на підсумок (`abortThrown`).
- `apps/terminal` — «Термінал» (робочий стіл, `ui.open("terminal")`): `shell::Terminal` у таску "terminal" (24 КБ PSRAM) від користувача сеансу + `Vt`
  (vt.* — UTF-8/ANSI -> клітинки, історія 300 рядків (без PSRAM — 150), стиснута, без LVGL) -> свій RGB565-кадр, lv_canvas, таймер 30 мс малює лише змінені рядки.
  Шрифти — `tools/mkterm.py` (misc-fixed з u8g2 -> termfonts.inc), рамки малюються кодом. Розмір — особисте "terminal"/font.
