# System

[Command line](README.md) · [Українською](../../shell/system.md)

## Information

| Command | Description |
|---|---|
| [`uname`](../../man/en/uname.md) | the OS and the board |
| [`lscpu`](../../man/en/lscpu.md) | processor and memory |
| [`lshw`](../../man/en/lshw.md) | what the device has |
| [`neofetch`](../../man/en/neofetch.md) | the device in short, with a logo |
| [`free`](../../man/en/free.md) | how much memory is free |
| [`uptime`](../../man/en/uptime.md) | how long the device has been running |
| [`reboot`](../../man/en/reboot.md) | restart the device |
| [`screenshot`](../../man/en/screenshot.md) | take a screenshot |
| [`man`](../../man/en/man.md) | help |
| [`cal`](../../man/en/cal.md) | calendar |
| [`bc`](../../man/en/bc.md) | arbitrary-precision calculator |
| [`who`](../../man/en/who.md) | who is connected |
| [`wall`](../../man/en/wall.md) | a message to all terminals |
| [`nohup`](../../man/en/nohup.md) | run in the background independently of the session |

## Time

| Command | Description |
|---|---|
| [`date`](../../man/en/date.md) | date and time |
| [`ntpdate`](../../man/en/ntpdate.md) | synchronize the clock now |
| [`timedatectl`](../../man/en/timedatectl.md) | time and time zone |

## Processes

| Command | Description |
|---|---|
| [`ps`](../../man/en/ps.md) | what is running |
| [`top`](../../man/en/top.md) | what loads the processor |
| [`jobs`](../../man/en/jobs.md) | background jobs |
| [`kill`](../../man/en/kill.md) | stop a process |
| [`killall`](../../man/en/killall.md) | stop processes by name |

## Packages

Apps are installed from a [catalogue](https://github.com/drronnie85/nilka_pkgs) (you can add your own). Only root can install and remove them.

Before installing, `pkg` shows which [permissions](users.md#app-permissions) the package asks for, and on upgrade only the new ones. It asks
separately if the package wants to run services as root: such a service can do anything.

| Command | Description |
|---|---|
| [`pkg`](../../man/en/pkg.md) | install, upgrade and remove packages |

How to make your own package: [Packages](../../lua/packages.md).

## Services

A service is a program that runs in the background and can start together with the device. There are built-in ones (`wifi`, `ssh`, `telnet`, `ftp`, `web`, `cron`,
`syslogd`) and yours in [Lua](../../lua/service.md).

| Command | Description |
|---|---|
| [`service`](../../man/en/service.md) | control services |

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
| [`crontab`](../../man/en/crontab.md) | commands on a schedule |

`/etc/crontab` holds lines `MIN HOUR DAY MONTH WEEKDAY COMMAND` (`*`, `1,5`, `1-5`, `*/15`; Sunday is 0 or 7), or
`@reboot` / `@hourly` / `@daily` / `@weekly` / `@monthly` / `@yearly COMMAND`; `NAME=VALUE` sets variables for the commands; `#` is a comment.
A command is a background shell started in `/` as root (seen in `ps` as `cron`), its output goes to `dmesg`. The time must be synchronized
(WiFi + SNTP); `@reboot` runs 3 s after startup. The table is reread every minute. To switch it off, `service cron stop`.

## System settings: prefs

What Settings change is stored as namespace / key pairs in a separate memory of the chip (NVS). Normally you don't touch them by hand.

| Command | Description |
|---|---|
| [`prefs`](../../man/en/prefs.md) | OS settings in NVS |

## Reset

| Command | Description |
|---|---|
| [`reset`](../../man/en/reset.md) | return the device to the initial state |

Erased: apps with their data, all users and **everything in `/home`**, settings, logs, both on the card and in the internal memory. Kept: music,
photos and the rest of the card's root, and `/flash/lua`. `-k` keeps WiFi, `-n` only shows what would be erased, `-y` doesn't ask, `-r` restarts
at the end (a message and a 5 s pause), `-v` shows every step. Make a [backup](backup.md) first. To erase the card itself, `mkfs /sd`.

`$?`: 0 is done, 1 is cancelled, 2 is wrong arguments.

## Logs

| Where | What |
|---|---|
| `dmesg` | since the last start |
| `/var/log/messages` | the same in a file, including previous starts |
| `/var/log/crash.log` | crash reports |

| Command | Description |
|---|---|
| [`dmesg`](../../man/en/dmesg.md) | system log |

- `/var/log/messages` is everything from `dmesg`, appended every 5 s (every 30 s without a card); above 256 KB it moves to `messages.1`.
- `/var/log/crash.log`: after a crash (panic, watchdog, brownout), the reason, task, backtrace and
  the last log lines before the reset. The screen says that the previous run crashed. Backtrace addresses are
  decoded by `xtensa-esp32s3-elf-addr2line -pfiaCe .pio/build/knob/firmware.elf 0x...` (of the same build).

## Sound and vibration

| Command | Description |
|---|---|
| [`beep`](../../man/en/beep.md) | make a tone |
| [`vibrate`](../../man/en/vibrate.md) | vibration |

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
