# System

[Command line](README.md) · [Українською](../../shell/system.md)

## Information

| Command | Description |
|---|---|
| `uname [-a\|-s\|-n\|-r\|-v\|-m]` | OS, board, version (`2026.12.11.3489` is the build date + number), LVGL/compiler, chip |
| `lscpu` | chip, cores, frequency, flash, PSRAM |
| `lshw` | board, screen, input, sound, reset reason, MAC |
| `neofetch` | everything in short, with a logo |
| `free` | internal RAM and PSRAM: total / free / minimum / largest block |
| `uptime` | how long it has been running |
| `reboot` | restart the device |
| `screenshot [FILE.png]` | screenshot (by default `~/screenshots/DATE_TIME.png`); on the Lilka, Select+Start; on the Knob, hold a finger on the screen and turn the encoder |
| `man [1\|3\|7] NAME`, `man -k WORD` | help from this documentation: commands and topics (`man ls`, `man cron`), Lua functions (`man ui.ask`); long pages go through `less`. If there is both a command and a Lua module, it shows the command; the module is `man 3 wifi` (1 shell, 3 Lua, 7 hardware). `-k` lists commands that mention WORD. The page is in the system language if there is a translation, otherwise in Ukrainian |
| `cal [-3] [-y] [-s] [[MONTH] YEAR]` | calendar; `-3` with the neighbouring months, `-s` week starts on Sunday |
| `bc [-l] [-e EXPR] [FILE]` | arbitrary-precision calculator: `echo "2^200" \| bc`, `scale=10; 1/3`; `-l` adds `s() c() a() l() e()`. No `if`/`while`/functions |
| `who`, `wall TEXT`, `nohup CMD` | sessions / a message to everyone / run in the background independently of the session |

## Time

| Command | Description |
|---|---|
| `date [+FORMAT]`, `date -s "YYYY-MM-DD HH:MM[:SS]"` | the format is as in strftime (`+%H:%M`); warns if the time is not synchronized |
| `ntpdate [SERVER]` | synchronize the clock now (pool.ntp.org by default) and show the offset |
| `timedatectl [status\|list-timezones\|set-timezone ZONE]` | time, UTC, zone and whether it is synchronized; ZONE is a name from `list-timezones`, IANA (`Europe/Kyiv`; any case) or a POSIX TZ (Settings → Device → Date and time) |

## Processes

| Command | Description |
|---|---|
| `ps [-T]` | processes: shell sessions (`sh`: SSH, telnet, USB; `kill` closes them) and their commands (`cmd`), Lua scripts (console, autostart, wallpaper), background commands, cron, with the user, PID, time, command; `-T` FreeRTOS tasks (stack, used, spare, RAM or PSRAM) |
| `top [-d SEC] [-n N] [-o FIELD] [-r]` | tasks with core load (CPU%: one core = 100%) and stacks (STACK size, USED the most used, SPARE what is left, STK RAM/PSRAM). Sort with `-o`: cpu (default) name pri core stack used spare, `-r` reversed; live: P cpu, M used, N name, S spare, `<` `>` neighbouring column, R reversed; `q` / ^C to quit |
| `jobs`, `kill PID...`, `killall NAME...` | jobs ([about them](language.md#jobs)); `kill` stops a process (Lua is interrupted, a command gets the same as ^C); `killall` by name (`lua`, `service`) |

## Packages

Apps are installed from a [catalogue](https://github.com/drronnie85/nilka_pkgs) (you can add your own). Only root can install and remove them.

Before installing, `pkg` shows which [permissions](users.md#app-permissions) the package asks for, and on upgrade only the new ones. It asks
separately if the package wants to run services as root: such a service can do anything.

| Command | Description |
|---|---|
| `pkg update`, `pkg search [WORD]` | update the repository indexes / search (`[i]` installed, `[u]` an upgrade is available) |
| `pkg install [-f] [--nodeps] [--root] NAME\|FILE.zip...` | install / upgrade a package from a repository (with its dependencies, sha256 is checked) or from a file (`-f` the same or an older version, or without the hardware from `requires`; `--root` agree to services running as root without a question) |
| `pkg upgrade [--root] [NAME...]` | upgrade installed packages to the versions in the repositories |
| `pkg sources`, `pkg source add\|rm URL` | repositories (`/etc/pkg/sources.list`; github.com/drronnie85/nilka_pkgs by default) |
| `pkg remove [-f] NAME`, `pkg purge [-f] NAME` | remove a package (purge also deletes the app's data in `~/appdata` of all users); refused without `-f` if other packages depend on it |
| `pkg autoremove` | remove libraries (packages with only `lib/`) nothing depends on |
| `pkg list`, `pkg info NAME\|FILE.zip`, `pkg files NAME`, `pkg owner PATH` | installed / description / the package's files / whose file it is (the database is `/var/lib/pkg`) |

How to make your own package: [Packages](../../lua/packages.md).

## Services

A service is a program that runs in the background and can start together with the device. There are built-in ones (`wifi`, `ssh`, `telnet`, `ftp`, `web`, `cron`,
`syslogd`) and yours in [Lua](../../lua/service.md).

| Command | Description |
|---|---|
| `service [list]` | all services: built-in (wifi, ssh, telnet, ftp, web, cron, syslogd) and Lua (`*`); `[ + ]` is enabled / started at boot |
| `service NAME status\|start\|stop\|restart` | state / control (built-in ones remember their state, as in Settings); `status` of a service that isn't running gives `$?` = 3 |
| `service NAME enable\|disable [--now]` | like systemctl: for Lua only the autostart ("Autostart" in Settings), `--now` also starts/stops it; for built-in ones the same as start/stop |
| `service NAME log [N]` | the last N (20) lines of the service's log |
| `service NAME restart-policy no\|on-failure\|always` | whether to restart a Lua service when it ends ("Restart" in Settings) |
| `service add [-u USER] [-s] [-m] SCRIPT [NAME]`, `service remove NAME`, `service reload` | a Lua service from a script (as root only if the script is in `/usr`, `/etc`, `/rom` or root's home; otherwise `-u USER`; `-s` is `screen=yes`: may show things on the screen; `-m` is `mic=yes`: may listen to the microphone) (the description is `/etc/services.d/NAME`, `exec=` can have arguments: `exec=/x.lua A "B C"`; see [Lua services](../../lua/service.md)) / remove / reread the folder |

## Schedule: cron

Commands that run by themselves at a given time. For example, to make a backup every night at three: `sudo crontab -`, paste the line, Ctrl+D.

```
# minute hour day month weekday command
0 3 * * *     backup -q -k 7
*/10 * * * *  lua /home/root/bin/weather.lua > /tmp/weather.txt
0 8 * * 1-5   echo "good morning" >> /home/log.txt
@reboot       wifi on
```

| Command | Description |
|---|---|
| `crontab [-l]`, `crontab FILE`, `crontab -`, `crontab -r` | show / replace with a file / replace with what you type / erase |

`/etc/crontab` holds lines `MIN HOUR DAY MONTH WEEKDAY COMMAND` (`*`, `1,5`, `1-5`, `*/15`; Sunday is 0 or 7), or
`@reboot` / `@hourly` / `@daily` / `@weekly` / `@monthly` / `@yearly COMMAND`; `NAME=VALUE` sets variables for the commands; `#` is a comment.
A command is a background shell started in `/` as root (seen in `ps` as `cron`), its output goes to `dmesg`. The time must be synchronized
(WiFi + SNTP); `@reboot` runs 3 s after startup. The table is reread every minute. To switch it off, `service cron stop`.

## System settings: prefs

What Settings change is stored as namespace / key pairs in a separate memory of the chip (NVS). Normally you don't touch them by hand.

| Command | Description |
|---|---|
| `prefs [list [NS]]`, `prefs get NS KEY`, `prefs set NS KEY VALUE`, `prefs rm NS [KEY]` | OS settings (NVS); passwords are hidden in the list (`get` shows them) |

## Reset

| Command | Description |
|---|---|
| `reset [-k] [-y] [-r] [-n]` | return the device to the freshly flashed state |

Erased: apps with their data, all users and **everything in `/home`**, settings, logs, both on the card and in the internal memory. Kept: music,
photos and the rest of the card's root, and `/flash/lua`. `-k` keeps WiFi, `-n` only shows what would be erased, `-y` doesn't ask, `-r` restarts
at the end. Make a [backup](backup.md) first. To erase the card itself, `mkfs /sd`.

`$?`: 0 is done, 1 is cancelled, 2 is wrong arguments.

## Logs

| Where | What |
|---|---|
| `dmesg` | since the last start |
| `/var/log/messages` | the same in a file, including previous starts |
| `/var/log/crash.log` | crash reports |

| Command | Description |
|---|---|
| `dmesg [-c] [-p] [-w] [-D\|-E]` | system log of this run with the time since startup (`-c` clears it afterwards); `-p` the last lines before the previous reset (after a panic / watchdog / reboot; not after power-off); `-w` follow new ones (^C to quit). Once the OS has started, the log isn't printed to USB-COM (only `dmesg`): `-E` prints it again, `-D` turns that off (until restart) |

- `/var/log/messages` is everything from `dmesg`, appended every 5 s (every 30 s without a card); above 256 KB it moves to `messages.1`.
- `/var/log/crash.log`: after a crash (panic, watchdog, brownout), the reason, task, PC and backtrace from the coredump and
  the last log lines before the reset. The screen says that the previous run crashed. Backtrace addresses are
  decoded by `xtensa-esp32s3-elf-addr2line -pfiaCe .pio/build/knob/firmware.elf 0x...` (of the same build).

## Sound and vibration

| Command | Description |
|---|---|
| `beep [-f HZ] [-l MS] [-r N] [-d MS]` | a tone from the buzzer or speaker: frequency (1000), length (200), repeats, pause |
| `vibrate [MS [STRENGTH]]`, `vibrate -e EFFECT` | vibration motor: a pulse (200 ms, 100 %) / an effect: click sharp bump double triple tick buzz alert |

## Hardware as files

Virtual files (the contents are as of the moment of reading; a write takes effect on closing, a refused value gives `sh: write error`,
`$?` = 1). They work with `cat`, `grep`, `echo V > F`, Files, FTP, Lua `io.open`/`io.lines`.

| File | Description |
|---|---|
| `/proc/version uptime meminfo cpuinfo mounts tasks processes wifi battery` | read-only |
| `/proc/sys/kernel/hostname`, `/etc/hostname` | network name (write to change it; root only): letters, digits, `-`, up to 32 characters |
| `/etc/timezone` | time zone: IANA (`Europe/Kyiv`) or your own POSIX TZ; write (root) an IANA name, a name from `timedatectl list-timezones` or a POSIX TZ. The values are in NVS, so they don't depend on which volume holds `/etc`; it can't be deleted |
| `/sys/class/backlight/lcd/brightness`, `max_brightness` | brightness 5..100 % (only boards with a controllable backlight) |
| `/sys/class/power_supply/battery/present capacity voltage_now status`, `power_supply/usb/online` | battery (`voltage_now` in µV; `status` is Charging/Discharging/Full/Unknown) |
| `/sys/class/net/wlan0/address operstate` | MAC, up/down |
| `/sys/class/sound/volume` | system volume 0..100 (if there is sound) |
| `/sys/class/vibro/enable`, `vibro/pulse` | vibration click 0/1; `echo "200 80" > pulse` is a pulse in ms and its strength |
| `/sys/class/tty/ttyS2/baud` | speed of `/dev/ttyS2` (9600 by default) |
| `/dev/null` | empty, swallows what is written |
| `/dev/zero`, `/dev/random`, `/dev/urandom` | zeros / random bytes without end: `head -c 16 /dev/urandom \| hexdump` |
| `/dev/ttyS2` | the board's UART (Lua `serial`): writing sends to the port; reading gives what was received and ends after 2 s of silence |
