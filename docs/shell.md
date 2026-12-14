# Консоль nilka

Busybox-подібна оболонка. Однакова через:

- **USB-COM** (115200) — увімкнена завжди: надрукуйте будь-що в порт, і з'явиться запрошення
  (одразу root — фізичний доступ; 15 хв бездіяльності — закривається до наступного вводу);
- **Telnet** (порт 23) — Settings → Network → Telnet: вкл/викл; вхід — `login:` і пароль користувача (див. «Користувачі»).

Редагування рядка: ←/→ (і ^B/^F), Home/End (^A/^E), Backspace, Del, ^U / ^K — стерти до початку / до кінця,
^W — слово ліворуч, ↑/↓ — історія (64 рядки), ^R — пошук в історії (ще ^R — старіший збіг, Enter — виконати,
інша клавіша — взяти в рядок, ^C/^G — скасувати), Tab — доповнення (перше слово — команда, далі — шляхи; кілька
варіантів — спільна частина, а якщо нема що додати — список), ^L — очистити екран, ^C — перервати команду / скинути
рядок, ^D — вийти. Стрілки — і `ESC [ x`, і `ESC O x` (PuTTY, Windows Terminal).
Корінь `/` віртуальний: `/flash` (внутрішня флеш), `/sd` (картка), `/home` — домашні папки користувачів
(`/home/nilka`, `/home/root`...; сама `/home` за замовчуванням — `/sd/home`), `/usr` — пакети (`/usr/apps`, `/usr/bin`,
`/usr/lib`; `/sd/usr`, без картки `/flash/usr`), `/etc`, `/var`, `/tmp`, `/rom`. Лапки `"..."` і `'...'`, `\` екранує.

## Конвеєри, списки, перенаправлення

| Запис | Що робить |
|---|---|
| `a \| b \| c` | вивід `a` — на вхід `b` (стадії виконуються по черзі, проміжне — у пам'яті, до 4 МБ) |
| `a; b` | по черзі |
| `a && b`, `a \|\| b` | `b` — лише якщо `a` вдалася / не вдалася |
| `a &` | фоном: у терміналі — задача з виводом у термінал (`[1] PID`, по завершенні `[1] Done`); у скрипті, cron, усередині рядка (`a & b`) — окремий таск з виводом у `dmesg` |
| `> F`, `>> F`, `< F` | stdout у файл / дописати / stdin з файлу |
| `2> F`, `2>> F`, `2>&1` | помилки у файл / дописати / туди ж, куди stdout |
| `/dev/null` | порожній файл, що поглинає запис: `cmd 2>/dev/null` |
| `$?` | код завершення останньої команди (0 — успіх, 1 — помилка, 127 — немає команди); `exit N` |
| `# ...` | коментар до кінця рядка |

Помилки команд ідуть у термінал повз конвеєр (як stderr). Lua-скрипт у конвеєрі читає вхід через `io.read`.

### Задачі (job control)

| Дія | Що робить |
|---|---|
| ^Z | зупинити команду переднього плану (`[1]+ Stopped`) і повернути запрошення; Lua-скрипт і команди з циклами справді стоять |
| `fg [%N]` | продовжити задачу на передньому плані (без номера — останню) |
| `bg [%N]` | продовжити зупинену у фоні (вивід — у термінал) |
| `jobs` | задачі цього термінала (`[1]+ Stopped ...`), далі — фонові з інших місць (`&` у скриптах, `nohup`, cron) |
| `kill PID` | перервати задачу (PID — з `[1] PID` або `ps`), і зупинену теж |
| `nohup CMD [ARGS]` | фоном, незалежно від сеансу (вивід — у `dmesg`) |

Кожна команда термінала — окремий таск; закрили сеанс — його задачі перериваються (як SIGHUP), `nohup` — ні.
Зупинена задача тримає свою копію оболонки: `cd` і змінні в ній не впливають на термінал.

### Сеанси

telnet приймає до трьох сеансів одночасно (четвертий — «too many sessions»); консоль USB-COM — ще один.
`who` — відкриті сеанси, `wall ТЕКСТ` (або `echo ТЕКСТ | wall`) — повідомлення в усі.

## Мова оболонки

Як у sh (POSIX), у терміналі й у скриптах. Незакінчена конструкція (`if` без `fi`, відкриті лапки, here-doc,
`|` / `&&` у кінці рядка) — рядки збираються далі із запрошенням `> `; ^C — скинути.

| Запис | Що робить |
|---|---|
| `if CMD; then ...; elif CMD; then ...; else ...; fi` | умова — код завершення (`[ ... ]`, `grep -q` тощо) |
| `for X in A B *.txt; do ...; done` | без `in` — по `$@` |
| `while CMD; do ...; done`, `until CMD; do ...; done` | `break [N]`, `continue [N]`; ^C перериває |
| `case $X in a\|b) ...;; *.lua) ...;; *) ...;; esac` | шаблони як у масках |
| `f() { ...; }`, `function f { ...; }` | функції: `$1..$9 $# $@`, `return N`, `local X[=...]` — до кінця функції, потім попереднє значення |
| `{ a; b; }` | група: `{ a; b; } \| wc -l`, `> файл` |
| `... done < F`, `... done \| cmd`, `cmd \| while read L; do ...; done` | перенаправлення й конвеєри для циклів, if, груп; `read` читає рядок за рядком |
| `$(cmd)`, `` `cmd` `` | підстановка виводу (без кінцевих переносів) |
| `$((1 + x * 2))` | ціла арифметика: `+ - * / % **`, порівняння, `&& \|\| !`, `?:`, `x=...` |
| `${X:-def}`, `${X:=def}`, `${X:+alt}`, `${#X}` | значення за замовчуванням / присвоїти / інше / довжина |
| `* ? [a-z] [!x]` | маски імен файлів (поза лапками); без збігу — лишається як є; `.файли` — лише з `.` у масці |
| `cmd <<EOF` ... `EOF` | here-doc (з підстановками; `<<'EOF'` — без, `<<-EOF` — прибрати табуляції) |
| `shift [N]`, `$#`, `"$@"`, `set -- A B` | параметри скрипта / функції; `"$@"` — кожен окремим словом |
| `~`, `~/x`, `~bob` | домашня папка (`$HOME`) / користувача bob |
| `$RANDOM` | випадкове 0..32767 |
| `set -e` / `-x` / `-u` (`+e` — вимкнути, `set -o` — стан) | вийти зі скрипта на першій невдалій команді (крім умов `if`/`while` і лівої частини `&&`/`\|\|`) / друкувати команди (`+ cmd args` у stderr) / незадана змінна — помилка |
| `trap 'CMD' EXIT`, `trap 'CMD' INT`, `trap - EXIT` | виконати при виході зі скрипта (і сеансу) / на ^C (потім EXIT); `trap` — список |
| `expr 3 + 4 \* 2`, `expr length S`, `expr substr S P N`, `expr index S C` | арифметика й порівняння (`= != < <= > >=`, `& \|`, дужки — окремими словами); результат 0 або порожньо — `$?` 1 |
| `type NAME`, `command -v NAME`, `command NAME ...` | що це (alias, функція, вбудована, файл з PATH) / шлях / виконати без alias і функцій |

У `"..."` зворотна скісна знімається лише перед `$`, `` ` ``, `"`, `\`; у `'...'` — усе буквально.

## Текст

| Команда | Опис |
|---|---|
| `cat [FILE...]` | без файлу — stdin |
| `head [-n N \| -N \| -c BYTES]`, `tail [-n N \| -N] [-f]` | `tail -f` — стежити за файлом (^C — вийти) |
| `wc [-lwc]` | рядки / слова / байти |
| `grep [-ivncloqFr] [-e] PAT [FILE...]` | регулярні вирази: `. * + ? ^ $ [...] \| \d \w \s`; `-F` — рядок, `-r` — у папках |
| `sort [-rnuf] [-k N] [-t SEP]` | |
| `uniq [-cdui]`, `cut -f LIST [-d SEP] [-s]` / `cut -c LIST`, `tr [-d] SET1 [SET2]` (`a-z`) | |
| `tee [-a] FILE...` | копія потоку у файли |
| `xargs [-n N] [CMD...]` | слова зі stdin — аргументами команди (за замовчуванням `echo`) |
| `find [PATH...] [-name GLOB] [-iname] [-path] [-type f\|d] [-size +N[kM]] [-empty] [-mindepth N] [-maxdepth N] [! \| -not] [-exec CMD {} ;] [-delete] [-print]` | |
| `seq [FIRST [STEP]] LAST`, `basename PATH [SUFFIX]`, `dirname PATH` | |
| `test EXPR`, `[ EXPR ]` | `-e -f -d -s -z -n`, `= !=`, `-eq -ne -lt -le -gt -ge`, `!` |
| `true`, `false`, `read [-p PROMPT] NAME...` | `read` — рядок з термінала (або stdin) у змінні |
| `sed [-n] [-E] [-i] [-e S] S [FILE...]` | `s/re/to/[g i p N]` (`&` — збіг), `p d q = y/abc/xyz/`, `a/i/c ТЕКСТ`; адреси `N`, `$`, `/re/`, `N,M`, `!`. Без `-E` — BRE (`\+ \? \|`); груп `\(...\)` немає |
| `awk [-F SEP] [-v X=Y] 'PROG' [FILE...]` | `BEGIN/END`, `шаблон {дія}`, `a,b {}`; `$0 $1 NF NR FS OFS`; масиви `a[k]`, `for (k in a)`, `delete`; `if while do for`, `next exit`; `print`, `printf`; `length substr index split sub gsub match sprintf tolower toupper int sqrt ...`. Без `getline` і перенаправлень усередині |
| `printf FORMAT [ARG...]` | `%s %d %x %f %c %%`, `\n \t \e`; формат повторюється, поки є аргументи |
| `diff [-U N] F1 F2` | уніфікований формат (кольори в терміналі); код 1 — є відмінності |
| `less [FILE...]`, `more` | (Lua) гортання: пробіл/b — сторінка, j/k/↑/↓, g/G, `/` — пошук (шаблон Lua; помилковий — як текст), n — далі, q — вийти (у конвеєрі — як cat) |
| `rev`, `yes [TEXT]` | `yes` у конвеєрі — до 10000 рядків |
| `md5sum`, `sha256sum`, `cksum` (CRC32), `base64 [-d]` | (Lua) файли або stdin, байти як є |

## Файли

| Команда | Опис |
|---|---|
| `ls [-lSr] [path]` | список за іменем (як у Linux, папки з `/`); `-S` — за розміром, `-r` — навпаки |
| `cd [dir]`, `pwd` | |
| `hexdump [-n BYTES] [-s OFFSET] [FILE]` | (Lua) за замовчуванням перші 512 байт, `-n 0` — увесь; без файлу — stdin |
| `echo [-n] [-e] TEXT... [> FILE]` | `-e` — `\n \t \e \c` |
| `nano FILE` | (пакет `nano`: `pkg install nano`) редактор у терміналі: стрілки, PgUp/PgDn, Home/End, ^S — зберегти, ^X — вийти, ^K / ^U — вирізати / вставити рядок, ^F — пошук, ^G — рядок |
| `lc [DIR [DIR2]]` | Lua Commander — двопанельний файловий менеджер як mc (пакет `lc`: `pkg install lc`; ліва панель — поточна папка або DIR, права — DIR2 чи `/home`): Tab — панель, Enter — папка / перегляд, Space — позначити, F3/3 перегляд, F4/4 правка (`$EDITOR` або `nano`, якщо встановлено), F5/5 копія, F6/6 перенос/перейменування, F7/7 папка, F8/8 видалити, F10/0/q вихід; цифри — для терміналів без F-клавіш |
| `du [-s] [-a] [-h] [PATH...]`, `stat PATH...` | розмір у КБ (`-h` — читабельно); `stat` — тип, розмір, ціль ярлика, справжній шлях |
| `ln -s TARGET [LINK]` | ярлик `.link` (як на робочому столі; файловий менеджер відкриває ціль) |
| `touch`, `mkdir [-p]`, `rm [-r] [-f]`, `rmdir`, `mv`, `cp` | |
| `df` | місце на flash/sd |
| `mkfs /sd` | форматувати SD-картку (FAT), без підтвердження |
| `mount` | що де змонтовано (flash, sd, усі bind з rw/ro) |
| `mount /sd`, `umount /sd` | змонтувати / відмонтувати картку (до перезавантаження) |
| `prefs [list [NS]]`, `prefs get NS KEY`, `prefs set NS KEY VALUE`, `prefs rm NS [KEY]` | налаштування (NVS); простір і ключ — до 15 символів |
| `reset [-k\|--keep-wifi] [-y] [-r\|--reboot] [-n\|--dry-run]` | скидання налаштувань — Lua-команда `/rom/bin/reset.lua` (його ж викликає Settings -> Скидання): наші простори prefs, `/etc/fstab`, `/etc/services.d`, `/etc/pkg`, встановлені пакети з даними (purge). Без `-y` питає (`yes`); `$?`: 0 — готово, 1 — скасовано, 2 — помилка аргументів |
| `prefs [list [NS]]`, `prefs get NS KEY`, `prefs set NS KEY VALUE`, `prefs rm NS [KEY]` | (Lua) налаштування ОС (NVS); паролі в списку сховані (`get` показує) |
| `prefs reset [--keep-wifi]` | те саме, що `reset -y`; далі `reboot` |
| `mount [--bind] [-r \| -o bind,ro] SRC DST` | bind: папка чи файл з /flash або /sd -> будь-який шлях (крім `/`, `/flash`, `/sd`, `/etc`, `/tmp`; папка, де лежить DST, має існувати — у корені можна будь-яке ім'я, напр. `/mnt`). `-r` — лише читання (запис, видалення, mkdir відхиляються; Lua `io.open` це не перевіряє). Зберігається в `/etc/fstab` (`SRC DST none bind[,ro]`, можна правити руками). `mount SRC /home` — перенести домашню папку (вміст не копіюється) |
| `umount DST` | прибрати bind (`umount /home` — назад на `/sd/home`) |
| `/tmp` | вбудований bind: `/sd/tmp` (без картки — `/flash/tmp`), очищується після кожного старту; Lua `os.tmpname()` дає ім'я тут |
| `/etc` | вбудований bind: `/sd/etc` (переживає `uploadfs`), без картки — `/flash/etc`; тут `fstab` |

## Система

| Команда | Опис |
|---|---|
| `uname [-a\|-s\|-n\|-r\|-v\|-m]` | ОС, плата, версія (`2026.12.11.3489` — дата збірки + номер), LVGL/компілятор, чип |
| `lscpu` | (Lua) чип, ядра, частота, flash, PSRAM |
| `lshw` | (Lua) плата, екран, ввід, звук, причина скидання, MAC |
| `neofetch` | (Lua) усе коротко з логотипом |
| `free` | внутрішня RAM і PSRAM: всього / вільно / мінімум / найбільший блок |
| `ps [-T]` | процеси: сеанси оболонки (`sh` — telnet, консоль; `kill` закриває) і їхні команди (`cmd`), Lua-скрипти (консоль, автозапуск, шпалери), фонові команди, cron — користувач, PID, час, команда; `-T` — таски FreeRTOS (стек, використано, запас, RAM чи PSRAM) |
| `top [-d SEC] [-n N]` | (Lua) таски з навантаженням ядер (CPU%: одне ядро = 100%) і пам'ять; `q` / ^C — вийти |
| `jobs`, `kill PID...`, `killall NAME...` | задачі (див. «Задачі»); `kill` — зупинити процес (Lua — перервати, команду — як ^C); `killall` — за іменем (`lua`, `service`) |
| `who`, `wall ТЕКСТ`, `nohup CMD` | сеанси / повідомлення всім / фоном незалежно від сеансу |
| `service [list]` | (Lua-команда, `/rom/bin/service.lua`) усі сервіси: вбудовані (wifi, telnet, ftp, web, cron, syslogd) і Lua (`*`); `[ + ]` — увімкнено / запуск при старті |
| `service NAME status\|start\|stop\|restart` | стан / керування (вбудовані запам'ятовують стан, як у Settings); `status` сервісу, що не працює, — `$?` = 3 |
| `service NAME enable\|disable` | Lua: запуск при старті + запустити/зупинити; вбудовані — як start/stop |
| `service NAME log [N]` | останні N (20) рядків логу сервісу |
| `service NAME restart-policy no\|on-failure\|always` | перезапуск Lua-сервісу після завершення |
| `service add SCRIPT [NAME]`, `service remove NAME`, `service reload` | Lua-сервіс зі скрипта (опис — `/etc/services.d/NAME`, `exec=` може мати аргументи: `exec=/x.lua A "B C"`; див. docs/lua-api.md) / прибрати / перечитати папку |
| `pkg update`, `pkg search [WORD]` | (Lua-команда, `/rom/bin/pkg.lua`) оновити індекси репозиторіїв / шукати (`[i]` — встановлено, `[u]` — є оновлення) |
| `pkg install [-f] [--nodeps] NAME\|FILE.zip...` | встановити / оновити пакет з репозиторію (із залежностями, перевірка sha256) або з файлу (`-f` — ту саму чи старішу версію, або без заліза з `requires`) |
| `pkg upgrade [NAME...]` | оновити встановлені до версій з репозиторіїв |
| `pkg sources`, `pkg source add\|rm URL` | репозиторії (`/etc/pkg/sources.list`; за замовч. github.com/drronnie85/nilka_pkgs) |
| `pkg remove [-f] NAME`, `pkg purge [-f] NAME` | видалити пакет (purge — і дані застосунку в `~/appdata` усіх користувачів); від пакета залежать інші — відмова без `-f` |
| `pkg autoremove` | видалити бібліотеки (пакети лише з `lib/`), від яких ніхто не залежить |
| `pkg list`, `pkg info NAME\|FILE.zip`, `pkg files NAME`, `pkg owner PATH` | встановлені / опис / файли пакета / чий файл (база — `/var/lib/pkg`) |
| `crontab [-l]`, `crontab FILE`, `crontab -`, `crontab -r` | (Lua) розклад `/etc/crontab` (див. нижче) |
| `date [+FORMAT]`, `date -s "YYYY-MM-DD HH:MM[:SS]"` | формат як у strftime (`+%H:%M`); без синхронізації часу — попередження |
| `uptime` | |
| `reboot` | |
| `usbdrive` | SD-картка як USB-флешка (див. нижче) |
| `dmesg [-c] [-p] [-w] [-D\|-E]` | системний лог поточного запуску з часом від старту (`-c` — потім очистити); `-p` — останні рядки перед минулим скиданням (після panic / watchdog / reboot; після вимкнення живлення — нема); `-w` — стежити за новими (^C — вийти). Після старту ОС лог у USB-COM не друкується (лише в `dmesg`): `-E` — друкувати знову, `-D` — вимкнути (до перезапуску) |
| `screenshot [FILE.png]` | (Lua) знімок екрана (за замовчуванням `~/screenshots/ДАТА_ЧАС.png`); на Лілці — Select+Start, на Knob — тримати палець на екрані й крутнути енкодер |

### /proc, /sys, /dev

Віртуальні файли (вміст — у момент читання; запис приймається при закритті, неприйняте значення — `sh: write error`,
`$?` = 1). Працюють `cat`, `grep`, `echo V > F`, Files, FTP, Lua `io.open`/`io.lines`.

| Файл | Опис |
|---|---|
| `/proc/version uptime meminfo cpuinfo mounts tasks processes wifi battery` | лише читання |
| `/proc/sys/kernel/hostname` | ім'я в мережі (запис — змінити) |
| `/sys/class/backlight/lcd/brightness`, `max_brightness` | яскравість 5..100 % (лише плати з керованою підсвіткою) |
| `/sys/class/power_supply/battery/present capacity voltage_now status`, `power_supply/usb/online` | батарея (`voltage_now` — мкВ; `status` — Charging/Discharging/Full/Unknown) |
| `/sys/class/net/wlan0/address operstate` | MAC, up/down |
| `/sys/class/sound/volume` | системна гучність 0..100 (є звук) |
| `/sys/class/vibro/enable`, `vibro/pulse` | віброклац 0/1; `echo "200 80" > pulse` — імпульс мс і сила |
| `/sys/class/tty/ttyS2/baud` | швидкість `/dev/ttyS2` (за замовч. 9600) |
| `/dev/null` | порожньо, поглинає запис |
| `/dev/zero`, `/dev/random`, `/dev/urandom` | нулі / випадкові байти без кінця: `head -c 16 /dev/urandom \| hexdump` |
| `/dev/ttyS2` | UART плати (Lua `serial`): запис — у порт; читання — прийняте, кінець після 2 с тиші |

### Залізо

| Команда | Опис |
|---|---|
| `beep [-f HZ] [-l MS] [-r N] [-d MS]` | (Lua) тон баззера чи динаміка: частота (1000), тривалість (200), повтори, пауза |
| `vibrate [MS [СИЛА]]`, `vibrate -e EFFECT` | (Lua) вібромотор: імпульс (200 мс, 100 %) / ефект click sharp bump double triple tick buzz alert |
| `gpio read PIN`, `gpio write PIN 0\|1`, `gpio mode PIN in\|out\|pullup\|pulldown\|od` | (Lua) піни розширення (`ext`): номер GPIO або підпис (`LED`, `P3`) |
| `gpio pwm PIN HZ DUTY`, `gpio adc PIN`, `gpio list` | ШІМ (DUTY 0..1), АЦП у мВ, піни й можливості |
| `i2cdetect [-y] [BUS [SDA SCL [HZ]]]` | (Lua) таблиця адрес I2C на шині `ext` (з SDA SCL — спершу налаштувати шину) |

### Розклад — cron

`/etc/crontab` — рядки `ХВ ГОД ДЕНЬ МІС ДЕНЬ_ТИЖНЯ КОМАНДА` (`*`, `1,5`, `1-5`, `*/15`; неділя — 0 або 7), або
`@reboot` / `@hourly` / `@daily` / `@weekly` / `@monthly` / `@yearly КОМАНДА`; `NAME=VALUE` — змінні для команд; `#` — коментар.
Команда — фонова оболонка з `cd /home` (видно в `ps` як `cron`), вивід — у `dmesg`. Потрібен синхронізований час
(WiFi + SNTP); `@reboot` — через 3 с після старту. Таблиця перечитується щохвилини. Вимкнути — `service cron stop`.

```
# /etc/crontab
*/10 * * * * lua /home/root/bin/weather.lua > /tmp/weather.txt
0 8 * * 1-5 echo "доброго ранку" >> /home/log.txt
@reboot wifi on
```

### Журнали — /var/log

`/var` — вбудований bind: `/sd/var` (без картки — `/flash/var`).
- `/var/log/messages` — усе з `dmesg`, дописується раз на 5 с (без картки — раз на 30 с); понад 256 КБ — у `messages.1`.
- `/var/log/crash.log` — після падіння (panic, watchdog, brownout): причина, таск, PC і backtrace з coredump,
  останні рядки логу перед скиданням. На екрані — повідомлення «Попередній запуск упав». Адреси backtrace
  розшифровує `xtensa-esp32s3-elf-addr2line -pfiaCe .pio/build/knob/firmware.elf 0x...` (тієї самої збірки).

## Користувачі

Як у Linux: `/etc/passwd`, `/etc/group`, `/etc/shadow` (хеш SHA-256 із сіллю; читає лише root). Немає файлів —
типові: **root** (uid 0, домашня папка `/home/root`) і **nilka** (uid 1000, `/home/nilka`), пароль обох — `nilka`;
групи `root` (root) і `sudo` (nilka). Файли з'являються з першою зміною; `reset` повертає типових. `useradd bob` —
домашня `/home/bob` (створюється одразу).

- Звичайний користувач не пише в `/etc`, `/var`, `/usr`, `/sys` (і їхні справжні папки на `/sd`, `/flash`) і в чужі
  домашні папки, не читає `/etc/shadow` — так системні Lua-команди й пакети ніхто, крім root, не підмінить. Решта
  (своя домашня, `/tmp`, `/sd`...) — усім.
- Дані застосунків (`~/appdata`: стан, налаштування Lua), робочий стіл (`~/desktop`) і знімки екрана (`~/screenshots`) —
  у домашній папці. Root (інтерфейс, сервіси, `sudo`) діє тут від імені `nilka`: стан гри однаковий з екрана й з консолі.
- Лише root: `reboot`, `mount`/`umount`, `mkfs`, `usbdrive`, `dmesg -E/-D`, зміна налаштувань (`prefs set`, WiFi,
  `hostname`), сервіси (start/stop/add...), пакети (install/remove/update), `ext pair`, керування користувачами;
  `kill` — лише своїх процесів (`ps` показує USER). Lua — те саме (`prefs.set`, `service.start`, `pkg.install`...
  -> «permission denied (need root)»).
- Telnet, FTP і Web — вхід користувачем ОС (власних паролів немає); FTP пише/читає з правами користувача;
  оновлення прошивки через Web — лише root. Консоль USB-COM — root. Застосунки з екрана (Lua з робочого
  столу, Files, шпалери) — від імені `nilka`; сам інтерфейс (Settings, Packages) — root. Сервіси — `user=` в описі
  (за замовчуванням root), cron — root.

| Команда | Опис |
|---|---|
| `whoami`, `id [-u\|-g\|-G] [-n] [USER]`, `groups [USER]` | (Lua) хто я / uid, gid, групи |
| `su [-] [USER] [-c CMD]` | стати USER (за замовч. root; пароль USER, root — без); `-c` — лише одна команда; `exit` — назад |
| `sudo CMD...`, `sudo -u USER CMD`, `sudo -s`, `sudo -k` | команда від root (члени групи `sudo`; пароль — свій, пам'ятається 5 хв у сеансі); `-s` — оболонка root до `exit`; `-k` — забути пароль |
| `passwd [USER]` | (Lua) змінити пароль: свій — зі старим, чужий — root |
| `useradd [-G GROUP,...] NAME`, `userdel NAME` | (Lua, root) додати (пароль — потім `passwd NAME`) / видалити |
| `usermod -aG GROUP,... USER`, `usermod -rG GROUP,... USER` | (Lua, root) додати до груп / прибрати з груп |

Запрошення — `user@nilka:/шлях$ ` (root — `#`). Settings -> Користувачі — те саме з екрана: пароль, sudo, додати/видалити.

## Мережа

`ifconfig`; `wifi [status|on|off|scan|connect SSID [PASS]|disconnect|forget SSID]` (Lua; пароль запам'ятовується після
успішного підключення, `connect SSID` без пароля — збережений). Усі мережеві команди нижче — теж Lua (`/rom/bin`).

| Команда | Опис |
|---|---|
| `wget [-q] [-O FILE\|-] URL...` | (Lua-команда, `/rom/bin/wget.lua`) завантажити у файл (за замовчуванням — ім'я з URL у поточній папці), `-O -` — у stdout; повідомлення — у stderr; помилка чи код >= 400 — `$?` = 1 |
| `curl [-o FILE] [-X METHOD] [-d DATA\|@-] [-i] [-f] URL` | HTTP(S)-запит, тіло — у stdout; `-d @-` — тіло зі stdin; `-i` — код і розмір; `-f` — помилка при коді >= 400 |
| `ping [-c N] [-W SEC] HOST` | ICMP echo (`-c 0` — до ^C) |
| `nslookup HOST...`, `host HOST...` | IPv4-адреса за іменем |
| `nc [-w SEC] HOST PORT`, `nc -l PORT` | TCP: рядки з термінала — у сокет, отримане — на екран (^C / ^D — кінець); зі stdin — надіслати і вивести відповідь (`echo QUIT \| nc host 21`) |
| `hostname [NAME]` | ім'я пристрою (mDNS, DHCP) |
| `ip [addr\|link\|route]` | адреси, інтерфейси, маршрути (як iproute2) |
| `iwlist [wlan0] scan` | мережі поруч: ESSID, канал, якість, шифрування |
| `ntpdate [SERVER]` | синхронізувати годинник зараз (за замовч. pool.ntp.org) і показати зсув |
| `mosquitto_pub [-h HOST] [-p PORT] [-u U -P P] -t TOPIC -m MSG [-q QOS] [-r]` | MQTT: надіслати (`-s` — зі stdin, `-n` — порожнє) |
| `mosquitto_sub [-h HOST] ... -t TOPIC... [-v] [-C N] [-W SEC]` | MQTT: підписатися й друкувати (`-v` — з топіком; ^C — вийти) |

Ім'я пристрою (Settings -> Network -> WiFi -> Ім'я; за замовчуванням `nilka-xxxxxx` з MAC — у кожного пристрою своє) —
mDNS: `telnet nilka-xxxxxx.local`, `ftp://nilka-xxxxxx.local`, `http://nilka-xxxxxx.local`.

Web (Settings -> Network -> Web): сторінка з інформацією й оновленням прошивки — вибрати
`.pio/build/<env>/firmware.bin` -> Upload; після запису пристрій перезапускається. Або з консолі:
`curl -u root:ПАРОЛЬ --data-binary @firmware.bin http://nilka-xxxxxx.local/update` (вхід — користувач ОС; оновлення — лише root).
`/info` — JSON, `/screenshot.png` — знімок екрана.

## Піни розширення — ext

Модуль extbridge по ESP-NOW (Knob, будь-яка плата) або власні піни плати (Лілка: P3–P8) — [протокол](ext-protocol.md).
Команда — Lua (`/rom/bin/ext.lua`) поверх `ext.*` (docs/lua-api.md).
Номер піна — GPIO пристрою (`ext info`).

| Команда | Опис |
|---|---|
| `ext [status]` | стан: джерело, модуль, канал, RTT, кадри |
| `ext on\|off`, `ext pair`, `ext forget` | модуль: увімкнути / сполучити (на модулі — BOOT 2 с) / забути |
| `ext source local\|module` | Лілка: свої піни чи модуль |
| `ext info` | чип, прошивка, піни і що вміють |
| `ext mode PIN in\|out\|pullup\|pulldown\|od [V]`, `ext write PIN V`, `ext read PIN` | GPIO |
| `ext pwm PIN HZ [DUTY%]` | ШІМ (`HZ` 0 — вимкнути) |
| `ext adc PIN`, `ext stream PIN [MS]` | АЦП: разово / потік подій (0 — стоп) |
| `ext watch PIN [MS]`, `ext events [SEC]` | стежити за піном (антидребезг, 0 — стоп) / вивести події |
| `ext blink PIN [N] [MS]` | N перемикань за розкладом модуля (рівні проміжки, хоч би як ішли кадри) |
| `ext i2c BUS SDA SCL [HZ]`, `ext scan [BUS]`, `ext xfer BUS ADDR NREAD [HEX]` | I2C: шина (HZ 0 — закрити), пошук, транзакція (запис HEX, потім читання) |
| `ext uart PORT RX TX BAUD`, `ext send PORT TEXT`, `ext recv PORT [SEC]` | UART (пін 255 — немає, BAUD 0 — закрити) |
| `ext shutdown` | усі піни — входи, шини закрити |

Налаштування пінів і шин запам'ятовуються й повторюються, коли модуль перепідключився. Settings -> Розширення — те саме з меню.

## Скрипти

- `lua` — REPL; `lua -e CODE`; `lua FILE [ARG...]`; `x.lua` — напряму.
- `sh FILE [ARG...]`, `./x.sh` — у підоболонці; `source FILE` / `. FILE` — у поточній.
  Файл виконується цілком (мова — вище), коментарі `#`, `$0..$9 $# $@`, `exit N` — завершує лише скрипт.

## Змінні і PATH

- `NAME=VALUE`, `export NAME=VALUE`, `unset NAME`, `env`; у рядку — `$NAME` / `${NAME}` (у `'...'` і після `\` — ні).
  Є `HOME`, `PATH`, `USER`, `SHELL`, `PWD`. `sh FILE` — змінні скрипта не виходять назовні, `source` — виходять.
- `PATH` = `/usr/bin:/rom/bin:$HOME/bin`: команда, якої нема серед вбудованих, шукається там як `NAME`, `NAME.sh`,
  `NAME.lua`. `/usr/bin` — команди пакетів (пише лише root), `/rom` — вбудовані в прошивку файли (лише читання):
  системні Lua-команди (`reset`, `pkg`, `service`, `wget`, `curl`, `ping`, `wifi`, `ext`, `top`, `less`, `md5sum`... —
  `help` показує список) і бібліотеки (`/rom/lua`: `getopt`, `termui`). Свої команди — у `~/bin`: вона остання, тож
  системну не підмінить (і чужий файл не виконається від root під `sudo`); `sudo`/`su` ставлять PATH цілі заново.
  `which NAME` — де вона. Tab доповнює і їх.
- `cd` без аргументу — додому, `cd -` — у попередню (`$OLDPWD`); `pushd DIR` / `popd` / `dirs [-c]` — стек папок.
- `alias ll='ls -l'`, `alias` — список, `unalias NAME` / `-a`; `\ll` — без alias. Розгортається лише перше слово команди.
- Історія в рядку, як у bash: `!!` — попередня команда, `!$` — її останнє слово, `!N` — N-та з `history`, `!-N` — N-та з
  кінця, `!ech` — остання, що починається з `ech`; розгорнутий рядок друкується перед виконанням. У `'...'` — ні.
- `PS1` — запрошення: `\u` користувач, `\h` ім'я, `\w` папка (`~` — домашня), `\W` остання частина, `\$` — `#` для root,
  `\n`, `\e` (ESC — кольори: `PS1='\e[32m\u\e[0m:\w\$ '`). За замовчуванням `\u@\h:\w\$ `.
- Історія (↑↓) зберігається у файл, як `~/.bash_history`: `$HISTFILE`, за замовчуванням `$HOME/.sh_history`
  (`HISTFILE=` у `/etc/profile` чи `~/.profile` — не зберігати). Після входу підвантажуються останні 64 команди; файл
  довший за 600 рядків обрізається до 300. Рядок, що починається з пробілу, у файл не пишеться; REPL `lua` — теж.
  `history [N]` — нумерований список, `history -c` — очистити.
- При вході (COM, telnet) виконуються `/etc/profile`, `$HOME/.profile` і `$HOME/.shrc` (як `source`): напр. alias, `PS1`,
  `export PATH=...`, `cd /sd`.

## Інше

`help`, `clear`, `sleep SECONDS` (^C перериває), `time CMD...`, `watch [-n SEC] CMD...` (^C — вийти), `exit` / `logout`.

## Оновлення Lua-файлів без розбирання

1. Прошити: `pio run -e knob -t upload`.
2. У COM-консолі: `usbdrive` — COM-порт зникне, на ПК з'явиться диск з SD-карткою.
3. Скопіювати файли, «Безпечно витягти» на ПК — пристрій перезапуститься, COM-порт повернеться.
