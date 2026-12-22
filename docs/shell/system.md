# Система

[Командний рядок](README.md)

## Відомості

| Команда | Опис |
|---|---|
| `uname [-a\|-s\|-n\|-r\|-v\|-m]` | ОС, плата, версія (`2026.12.11.3489` — дата збірки + номер), LVGL/компілятор, чип |
| `lscpu` | чип, ядра, частота, flash, PSRAM |
| `lshw` | плата, екран, ввід, звук, причина скидання, MAC |
| `neofetch` | усе коротко з логотипом |
| `free` | внутрішня RAM і PSRAM: всього / вільно / мінімум / найбільший блок |
| `uptime` | скільки працює від запуску |
| `reboot` | перезапустити пристрій |
| `screenshot [FILE.png]` | знімок екрана (за замовчуванням `~/screenshots/ДАТА_ЧАС.png`); на Лілці — Select+Start, на Knob — тримати палець на екрані й крутнути енкодер |
| `man [1\|3\|7] NAME`, `man -k WORD` | довідка з цієї документації: команди й теми (`man ls`, `man cron`), Lua-функції (`man ui.ask`); довга — через `less`. Є і команда, і модуль Lua — показує команду, модуль — `man 3 wifi` (1 — оболонка, 3 — Lua, 7 — залізо). `-k` — команди, де трапляється WORD |
| `cal [-3] [-y] [-s] [[MONTH] YEAR]` | календар; `-3` — сусідні місяці, `-s` — тиждень з неділі |
| `bc [-l] [-e EXPR] [FILE]` | калькулятор довільної точності: `echo "2^200" \| bc`, `scale=10; 1/3`; `-l` — ще й `s() c() a() l() e()`. Без `if`/`while`/функцій |
| `who`, `wall ТЕКСТ`, `nohup CMD` | сеанси / повідомлення всім / фоном незалежно від сеансу |

## Час

| Команда | Опис |
|---|---|
| `date [+FORMAT]`, `date -s "YYYY-MM-DD HH:MM[:SS]"` | формат як у strftime (`+%H:%M`); без синхронізації часу — попередження |
| `ntpdate [SERVER]` | синхронізувати годинник зараз (за замовч. pool.ntp.org) і показати зсув |
| `timedatectl [status\|list-timezones\|set-timezone ZONE]` | час, UTC, пояс і чи синхронізовано; ZONE — назва з `list-timezones`, IANA (`Europe/Kyiv`; без регістру) або POSIX TZ (Параметри → Пристрій → Дата й час) |

## Процеси

| Команда | Опис |
|---|---|
| `ps [-T]` | процеси: сеанси оболонки (`sh` — SSH, telnet, USB; `kill` закриває) і їхні команди (`cmd`), Lua-скрипти (консоль, автозапуск, шпалери), фонові команди, cron — користувач, PID, час, команда; `-T` — таски FreeRTOS (стек, використано, запас, RAM чи PSRAM) |
| `top [-d SEC] [-n N] [-o FIELD] [-r]` | таски з навантаженням ядер (CPU%: одне ядро = 100%) і стеками (STACK — розмір, USED — найбільше використано, SPARE — запас, STK — RAM/PSRAM). Сортування `-o`: cpu (типово) name pri core stack used spare, `-r` — навпаки; наживо: P cpu, M used, N name, S spare, `<` `>` — сусідня колонка, R — навпаки; `q` / ^C — вийти |
| `jobs`, `kill PID...`, `killall NAME...` | задачі ([про них](language.md#задачі)); `kill` — зупинити процес (Lua — перервати, команду — як ^C); `killall` — за іменем (`lua`, `service`) |

## Пакети

Застосунки ставляться з [каталогу](https://github.com/drronnie85/nilka_pkgs) (можна додати свій). Видаляти й ставити може лише root.

| Команда | Опис |
|---|---|
| `pkg update`, `pkg search [WORD]` | оновити індекси репозиторіїв / шукати (`[i]` — встановлено, `[u]` — є оновлення) |
| `pkg install [-f] [--nodeps] NAME\|FILE.zip...` | встановити / оновити пакет з репозиторію (із залежностями, перевірка sha256) або з файлу (`-f` — ту саму чи старішу версію, або без заліза з `requires`) |
| `pkg upgrade [NAME...]` | оновити встановлені до версій з репозиторіїв |
| `pkg sources`, `pkg source add\|rm URL` | репозиторії (`/etc/pkg/sources.list`; за замовч. github.com/drronnie85/nilka_pkgs) |
| `pkg remove [-f] NAME`, `pkg purge [-f] NAME` | видалити пакет (purge — і дані застосунку в `~/appdata` усіх користувачів); від пакета залежать інші — відмова без `-f` |
| `pkg autoremove` | видалити бібліотеки (пакети лише з `lib/`), від яких ніхто не залежить |
| `pkg list`, `pkg info NAME\|FILE.zip`, `pkg files NAME`, `pkg owner PATH` | встановлені / опис / файли пакета / чий файл (база — `/var/lib/pkg`) |

Як зробити свій пакет — [Пакети](../lua/packages.md).

## Сервіси

Сервіс — програма, що працює у фоні й може стартувати разом із пристроєм. Є вбудовані (`wifi`, `ssh`, `telnet`, `ftp`, `web`, `cron`,
`syslogd`) і ваші на [Lua](../lua/service.md).

| Команда | Опис |
|---|---|
| `service [list]` | усі сервіси: вбудовані (wifi, ssh, telnet, ftp, web, cron, syslogd) і Lua (`*`); `[ + ]` — увімкнено / запуск при старті |
| `service NAME status\|start\|stop\|restart` | стан / керування (вбудовані запам'ятовують стан, як у Параметрах); `status` сервісу, що не працює, — `$?` = 3 |
| `service NAME enable\|disable [--now]` | як systemctl: Lua — лише автозапуск (у Параметрах «Автозапуск»), `--now` — ще й запустити/зупинити; вбудовані — як start/stop |
| `service NAME log [N]` | останні N (20) рядків логу сервісу |
| `service NAME restart-policy no\|on-failure\|always` | перезапуск Lua-сервісу після завершення (у Параметрах «Рестарт») |
| `service add [-u USER] [-s] [-m] SCRIPT [NAME]`, `service remove NAME`, `service reload` | Lua-сервіс зі скрипта (від root — лише зі скрипта в `/usr`, `/etc`, `/rom` або домашній root; інакше `-u USER`; `-s` — `screen=yes`: може показувати на екрані; `-m` — `mic=yes`: може слухати мікрофон) (опис — `/etc/services.d/NAME`, `exec=` може мати аргументи: `exec=/x.lua A "B C"`; див. [Сервіси Lua](../lua/service.md)) / прибрати / перечитати папку |

## Розклад — cron

Команди, що виконуються самі у вказаний час. Приклад — щоночі о третій робити резервну копію: `sudo crontab -` , вставити рядок, Ctrl+D.

```
# хвилина година день місяць день_тижня команда
0 3 * * *     backup -q -k 7
*/10 * * * *  lua /home/root/bin/weather.lua > /tmp/weather.txt
0 8 * * 1-5   echo "доброго ранку" >> /home/log.txt
@reboot       wifi on
```

| Команда | Опис |
|---|---|
| `crontab [-l]`, `crontab FILE`, `crontab -`, `crontab -r` | показати / замінити файлом / замінити введеним / стерти |

`/etc/crontab` — рядки `ХВ ГОД ДЕНЬ МІС ДЕНЬ_ТИЖНЯ КОМАНДА` (`*`, `1,5`, `1-5`, `*/15`; неділя — 0 або 7), або
`@reboot` / `@hourly` / `@daily` / `@weekly` / `@monthly` / `@yearly КОМАНДА`; `NAME=VALUE` — змінні для команд; `#` — коментар.
Команда — фонова оболонка з `cd /home` (видно в `ps` як `cron`), вивід — у `dmesg`. Потрібен синхронізований час
(WiFi + SNTP); `@reboot` — через 3 с після старту. Таблиця перечитується щохвилини. Вимкнути — `service cron stop`.

## Налаштування системи — prefs

Те, що змінюють Параметри, зберігається парами «простір / ключ» в окремій пам'яті чипа (NVS). Зазвичай руками їх не чіпають.

| Команда | Опис |
|---|---|
| `prefs [list [NS]]`, `prefs get NS KEY`, `prefs set NS KEY VALUE`, `prefs rm NS [KEY]` | налаштування ОС (NVS); паролі в списку сховані (`get` показує) |

## Скидання

| Команда | Опис |
|---|---|
| `reset [-k] [-y] [-r] [-n]` | повернути пристрій до стану «щойно прошитий» |

Стирається: застосунки з даними, усі користувачі й **усе в `/home`**, налаштування, журнали — і на картці, і у внутрішній пам'яті. Лишається: музика,
фото й інше в корені картки та `/flash/lua`. `-k` — зберегти WiFi, `-n` — лише показати, що зітреться, `-y` — не питати, `-r` — перезапустити
наприкінці. Спершу зробіть [копію](backup.md). Стерти саму картку — `mkfs /sd`.

`$?`: 0 — готово, 1 — скасовано, 2 — неправильні аргументи.

## Журнали

| Де | Що |
|---|---|
| `dmesg` | від останнього запуску |
| `/var/log/messages` | те саме у файлі, з попередніх запусків теж |
| `/var/log/crash.log` | звіти про падіння |

| Команда | Опис |
|---|---|
| `dmesg [-c] [-p] [-w] [-D\|-E]` | системний лог поточного запуску з часом від старту (`-c` — потім очистити); `-p` — останні рядки перед минулим скиданням (після panic / watchdog / reboot; після вимкнення живлення — нема); `-w` — стежити за новими (^C — вийти). Після старту ОС лог у USB-COM не друкується (лише в `dmesg`): `-E` — друкувати знову, `-D` — вимкнути (до перезапуску) |

- `/var/log/messages` — усе з `dmesg`, дописується раз на 5 с (без картки — раз на 30 с); понад 256 КБ — у `messages.1`.
- `/var/log/crash.log` — після падіння (panic, watchdog, brownout): причина, таск, PC і backtrace з coredump,
  останні рядки логу перед скиданням. На екрані — повідомлення «Попередній запуск упав». Адреси backtrace
  розшифровує `xtensa-esp32s3-elf-addr2line -pfiaCe .pio/build/knob/firmware.elf 0x...` (тієї самої збірки).

## Звук і вібрація

| Команда | Опис |
|---|---|
| `beep [-f HZ] [-l MS] [-r N] [-d MS]` | тон баззера чи динаміка: частота (1000), тривалість (200), повтори, пауза |
| `vibrate [MS [СИЛА]]`, `vibrate -e EFFECT` | вібромотор: імпульс (200 мс, 100 %) / ефект click sharp bump double triple tick buzz alert |

## Залізо як файли

Віртуальні файли (вміст — у момент читання; запис приймається при закритті, неприйняте значення — `sh: write error`,
`$?` = 1). Працюють `cat`, `grep`, `echo V > F`, Files, FTP, Lua `io.open`/`io.lines`.

| Файл | Опис |
|---|---|
| `/proc/version uptime meminfo cpuinfo mounts tasks processes wifi battery` | лише читання |
| `/proc/sys/kernel/hostname`, `/etc/hostname` | ім'я в мережі (запис — змінити; лише root): літери, цифри, `-`, до 32 символів |
| `/etc/timezone` | часовий пояс: IANA (`Europe/Kyiv`) або свій POSIX TZ; запис (root) — IANA, назва з `timedatectl list-timezones` чи POSIX TZ. Значення в NVS, тож не залежать від того, на якому томі `/etc`; видалити не можна |
| `/sys/class/backlight/lcd/brightness`, `max_brightness` | яскравість 5..100 % (лише плати з керованою підсвіткою) |
| `/sys/class/power_supply/battery/present capacity voltage_now status`, `power_supply/usb/online` | батарея (`voltage_now` — мкВ; `status` — Charging/Discharging/Full/Unknown) |
| `/sys/class/net/wlan0/address operstate` | MAC, up/down |
| `/sys/class/sound/volume` | системна гучність 0..100 (є звук) |
| `/sys/class/vibro/enable`, `vibro/pulse` | віброклац 0/1; `echo "200 80" > pulse` — імпульс мс і сила |
| `/sys/class/tty/ttyS2/baud` | швидкість `/dev/ttyS2` (за замовч. 9600) |
| `/dev/null` | порожньо, поглинає запис |
| `/dev/zero`, `/dev/random`, `/dev/urandom` | нулі / випадкові байти без кінця: `head -c 16 /dev/urandom \| hexdump` |
| `/dev/ttyS2` | UART плати (Lua `serial`): запис — у порт; читання — прийняте, кінець після 2 с тиші |
