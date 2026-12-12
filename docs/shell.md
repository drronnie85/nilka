# Консоль nilka

Busybox-подібна оболонка. Однакова через:

- **USB-COM** (115200) — увімкнена завжди: надрукуйте будь-що в порт, і з'явиться запрошення
  (без пароля; 15 хв бездіяльності — закривається до наступного вводу);
- **Telnet** (порт 23) — Settings → Network → Telnet: вкл/викл і пароль (видно в меню; довгий тап / Start на паролі — згенерувати новий простий).

Редагування рядка: ←/→ (і ^B/^F), Home/End (^A/^E), Backspace, Del, ^U / ^K — стерти до початку / до кінця,
^W — слово ліворуч, ↑/↓ — історія (32 рядки), Tab — доповнення (перше слово — команда, далі — шляхи; кілька
варіантів — спільна частина, а якщо нема що додати — список), ^L — очистити екран, ^C — перервати команду / скинути
рядок, ^D — вийти. Стрілки — і `ESC [ x`, і `ESC O x` (PuTTY, Windows Terminal).
Корінь `/` віртуальний: `/flash` (внутрішня флеш), `/sd` (картка) і `/home` — домашня папка (за замовчуванням
`/sd/home`; там стан Lua-скриптів, тож він переживає перезапис flash). Перенаправлення `>` і `>>`, лапки.

## Файли

| Команда | Опис |
|---|---|
| `ls [-lSr] [path]` | список за іменем (як у Linux, папки з `/`); `-S` — за розміром, `-r` — навпаки |
| `cd [dir]`, `pwd` | |
| `cat FILE...`, `head [-n N] FILE`, `hexdump [-n BYTES] FILE`, `wc FILE` | |
| `echo [-n] TEXT... [> FILE]` | |
| `touch`, `mkdir`, `rm [-r]`, `rmdir`, `mv`, `cp` | |
| `df` | місце на flash/sd |
| `mkfs /sd` | форматувати SD-картку (FAT), без підтвердження |
| `mount` | що де змонтовано (flash, sd, усі bind з rw/ro) |
| `mount /sd`, `umount /sd` | змонтувати / відмонтувати картку (до перезавантаження) |
| `prefs [list [NS]]`, `prefs get NS KEY`, `prefs set NS KEY VALUE`, `prefs rm NS [KEY]` | налаштування (NVS); простір і ключ — до 15 символів |
| `prefs reset [--keep-wifi]` | скидання налаштувань (як Settings -> Скидання): prefs, `/etc/fstab`, `/home/autorun`; далі `reboot` |
| `mount [--bind] [-r \| -o bind,ro] SRC DST` | bind: папка чи файл з /flash або /sd -> будь-який шлях (крім `/`, `/flash`, `/sd`, `/etc`, `/tmp`; папка, де лежить DST, має існувати — у корені можна будь-яке ім'я, напр. `/mnt`). `-r` — лише читання (запис, видалення, mkdir відхиляються; Lua `io.open` це не перевіряє). Зберігається в `/etc/fstab` (`SRC DST none bind[,ro]`, можна правити руками). `mount SRC /home` — перенести домашню папку (вміст не копіюється) |
| `umount DST` | прибрати bind (`umount /home` — назад на `/sd/home`) |
| `/tmp` | вбудований bind: `/sd/tmp` (без картки — `/flash/tmp`), очищується після кожного старту; Lua `os.tmpname()` дає ім'я тут |
| `/etc` | вбудований bind: `/sd/etc` (переживає `uploadfs`), без картки — `/flash/etc`; тут `fstab` (старий `/flash/etc/fstab` читається, якщо нового нема) |

## Система

| Команда | Опис |
|---|---|
| `uname [-a\|-s\|-n\|-r\|-v\|-m]` | ОС, плата, версія (`2026.12.11.3489` — дата збірки + номер), LVGL/компілятор, чип |
| `lscpu` | чип, ядра, частота, flash, PSRAM |
| `lshw` | плата, екран, ввід, звук, причина скидання, MAC |
| `neofetch` | усе коротко з логотипом |
| `free` | внутрішня RAM і PSRAM: всього / вільно / мінімум / найбільший блок |
| `ps` | таски: стек, використано, запас, RAM чи PSRAM |
| `uptime` | |
| `reboot` | |
| `usbdrive` | SD-картка як USB-флешка (див. нижче) |
| `dmesg [-c] [-p]` | системний лог поточного запуску з часом від старту (`-c` — потім очистити); `-p` — останні рядки перед минулим скиданням (після panic / watchdog / reboot; після вимкнення живлення — нема) |
| `screenshot [FILE.png]` | знімок екрана (за замовчуванням `/home/screenshots/ДАТА_ЧАС.png`); на Лілці — Select+Start, на Knob — тримати палець на екрані й крутнути енкодер |

### Журнали — /var/log

`/var` — вбудований bind: `/sd/var` (без картки — `/flash/var`).
- `/var/log/messages` — усе з `dmesg`, дописується раз на 5 с (без картки — раз на 30 с); понад 256 КБ — у `messages.1`.
- `/var/log/crash.log` — після падіння (panic, watchdog, brownout): причина, таск, PC і backtrace з coredump,
  останні рядки логу перед скиданням. На екрані — повідомлення «Попередній запуск упав». Адреси backtrace
  розшифровує `xtensa-esp32s3-elf-addr2line -pfiaCe .pio/build/knob/firmware.elf 0x...` (тієї самої збірки).

## Мережа

`ifconfig`; `wifi [status|on|off|scan|connect SSID [PASS]|disconnect|forget SSID]`.

Ім'я пристрою (Settings -> Network -> WiFi -> Ім'я; за замовчуванням `nilka-xxxxxx` з MAC — у кожного пристрою своє) —
mDNS: `telnet nilka-xxxxxx.local`, `ftp://nilka-xxxxxx.local`, `http://nilka-xxxxxx.local`.

Web (Settings -> Network -> Web): сторінка з інформацією й оновленням прошивки — вибрати
`.pio/build/<env>/firmware.bin` -> Upload; після запису пристрій перезапускається. Або з консолі:
`curl --data-binary @firmware.bin http://nilka-xxxxxx.local/update` (з паролем — `-u :ПАРОЛЬ`).
`/info` — JSON, `/screenshot.png` — знімок екрана.

## Скрипти

- `lua` — REPL; `lua -e CODE`; `lua FILE [ARG...]`; `x.lua` — напряму.
- `sh FILE [ARG...]`, `./x.sh` — у підоболонці; `source FILE` / `. FILE` — у поточній.
  Коментарі `#`, `$0..$9 $# $@`, `exit`.

## Змінні і PATH

- `NAME=VALUE`, `export NAME=VALUE`, `unset NAME`, `env`; у рядку — `$NAME` / `${NAME}` (у `'...'` і після `\` — ні).
  Є `HOME`, `PATH`, `USER`, `SHELL`, `PWD`. `sh FILE` — змінні скрипта не виходять назовні, `source` — виходять.
- `PATH` = `/home/bin:/sd/bin:/flash/bin`: команда, якої нема серед вбудованих, шукається там як `NAME`, `NAME.sh`,
  `NAME.lua` — свої команди кладіть у `/home/bin` (переживає перезапис flash). `which NAME` — де вона. Tab доповнює і їх.
- При вході (COM, telnet) виконуються `/etc/profile` і `$HOME/.profile` (як `source`): напр. `export PATH=...`, `cd /sd`.

## Інше

`help`, `clear`, `sleep SECONDS`, `exit` / `logout`.

## Оновлення Lua-файлів без розбирання

1. Прошити: `pio run -e knob -t upload`.
2. У COM-консолі: `usbdrive` — COM-порт зникне, на ПК з'явиться диск з SD-карткою.
3. Скопіювати файли, «Безпечно витягти» на ПК — пристрій перезапуститься, COM-порт повернеться.
