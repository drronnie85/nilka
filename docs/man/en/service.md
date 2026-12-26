# service

Control services

```
service [list]
service NAME status|start|stop|restart
service NAME enable|disable [--now]
service NAME log [N]
service NAME restart-policy no|on-failure|always
service add [-u USER] [-s] [-m] SCRIPT [NAME]
service remove NAME
service reload
```

A service is a program that runs in the background. Built-in ones: `wifi ssh telnet ftp web cron syslogd`; the others are in Lua, marked with `*`.

- `list` — all services; `[ + ]` is enabled
- `status` — state; not running gives `$?` = 3
- `start`, `stop`, `restart` — start, stop, restart; built-in ones remember their state
- `enable`, `disable` — whether to start with the device; `--now` also does it right away
- `log [N]` — the last N (20) lines of the service's log
- `restart-policy` — whether to start a Lua service again when it ends
- `add` — make a service from a script, enable and start it
- `remove` — remove the service
- `reload` — reread `/etc/services.d`

## Options of add

- `-u USER` — whose rights it has; root by default, then the script must be in `/usr`, `/etc`, `/rom` or root's home
- `-s` — may show things on the screen
- `-m` — may listen to the microphone

The description of a service is `/etc/services.d/NAME`; `exec=` can have arguments: `exec=/x.lua A "B C"`.

## Examples

```
sudo service ftp start
sudo service add -u nilka ~/clock.lua
```

See also: [ps](ps.md), [crontab](crontab.md), [perm](perm.md).
