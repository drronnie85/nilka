# Command line

[Українською](../../shell/README.md)

You can drive the device with text, just like a Linux computer: walk through folders, run programs, write scripts. If you know
bash, you already know most of the commands; if not, start with the [first few](#first-commands) below.

| Topic | What is there |
|---|---|
| [Files and text](files.md) | `ls`, `cp`, `grep`, `sed`, archives, disks |
| [Language and scripts](language.md) | pipelines, loops, variables, background jobs, aliases |
| [System](system.md) | processes, services, packages, schedule, logs, sound |
| [Network](network.md) | WiFi, SSH and keys, FTP, web, `curl`, `ping`, MQTT |
| [Users and rights](users.md) | passwords, `sudo`, who can do what |
| [Backup](backup.md) | `backup`, `restore` |
| [Pins](pins.md) | `ext`, `gpio`, `i2cdetect` |

Every command has [its own page](../../man/en). To read them on the device itself, install the manual: `sudo pkg install man`; then `man ls`,
`man cron`, and `man -k wifi` to search. `help` lists the commands and `COMMAND --help` gives a short hint: these are always there.

## How to log in

| From | How | As whom |
|---|---|---|
| **SSH**: any computer in the same network | `ssh nilka@192.168.1.50`; the address is in Settings → Apps → Servers | a user with their password |
| **USB** | open the device's port in a terminal (115200, e.g. `pio device monitor`) and press Enter | root at once: whoever holds the device is the administrator |
| **on the screen** | main menu → Terminal | whoever is logged in on the screen |
| **Telnet** | `telnet 192.168.1.50`; off by default, because the password travels as plain text | a user with their password |

A name works instead of the address: `ssh nilka@nilka-xxxxxx.local` (Settings → Device → Name). A USB session closes after 15 idle minutes.

**In the on-screen Terminal without a keyboard:** tap or A to type a line; long press or Start for the missing keys
(Ctrl+C, Tab, Esc) and the font size; the ring scrolls. With a physical keyboard (simulator only so far) it is as on a computer: Shift+PgUp/PgDn for the
screen history, Ctrl+= / Ctrl+- for the font, Win+Space for the layout.

## First commands

```
help                         # all commands
ls /sd                       # what is on the card
cd /sd/photos                # go to a folder; plain cd goes home
cp a.jpg /home/nilka/        # copy
df -h                        # how much space there is
pkg search                   # which apps can be installed
sudo pkg install asteroids   # install one (a system action, so it needs sudo)
ps                           # what is running now
dmesg                        # system log
sudo reboot                  # restart
```

Put spaces between the parts of a command; quote a name that has a space in it: `cat "my file.txt"`. The prompt ends with `$` for a regular user and with `#` for root.

## Folders

The root `/` is not a real disk: it brings together two memories and the system folders.

| Folder | What it is | Where it really is |
|---|---|---|
| `/sd` | SD card | |
| `/flash` | internal memory | |
| `/home` | home folders: `/home/nilka`, `/home/root`…; `~` is yours | `/sd/home` |
| `/usr` | installed packages | `/sd/usr` |
| `/etc` | system settings: users, services, schedule | `/sd/etc` |
| `/var` | logs and the package database | `/sd/var` |
| `/tmp` | temporary; cleared at startup | `/sd/tmp` |
| `/rom` | built into the firmware, read-only | firmware |
| `/proc`, `/sys`, `/dev` | state and hardware as files, see [here](system.md#hardware-as-files) | nowhere |

**Without a card** everything in the last column moves to `/flash` (`/flash/home`, `/flash/etc`…). So if you take the card out, the apps and
settings on it disappear; put it back and they return.

## Input line

| Keys | Action |
|---|---|
| Tab | complete a command, path, package or service name; if there are several, show them |
| ↑ ↓ | previous commands |
| Ctrl+R | search previous commands; again for an older match, Enter to run |
| ← →, Home / End (Ctrl+A / Ctrl+E) | move along the line |
| Ctrl+U / Ctrl+K / Ctrl+W | erase to the start / to the end / a word |
| Ctrl+L | clear the screen |
| Ctrl+C | interrupt the command |
| Ctrl+Z | suspend it ([jobs](language.md#jobs)) |
| Ctrl+D | log out |

In this documentation `[...]` is optional, `A\|B` is one of the two, `FILE...` can be several. `$?` is the exit code: 0 means success.

## Other

[`help`](../../man/en/help.md), [`man`](../../man/en/man.md), [`clear`](../../man/en/clear.md), [`sleep`](../../man/en/sleep.md), [`time`](../../man/en/time.md), [`watch`](../../man/en/watch.md), [`history`](../../man/en/history.md), [`exit`](../../man/en/exit.md).

### Completion for your own commands

Tab takes its hints from text files: `/rom/share/complete/COMMAND`, `/usr/share/complete/COMMAND` (packages),
`~/.config/complete/COMMAND` (yours); the first one found is used. A line is `CONTEXT: WORDS`. CONTEXT is the preceding arguments (`*` is
any word, `...` at the end is any number more, empty is the first argument; if several match, the most specific wins). WORDS are the options and
the sources `@commands @services @packages @avail @permissions @users @files @dirs`. Without a rule, paths are completed.

```
: list reload add remove @services
*: status start stop restart enable disable log restart-policy
* restart-policy: no on-failure always
add -u: @users
```
