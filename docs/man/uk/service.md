# service

Керувати сервісами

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

Сервіс — програма, що працює у фоні. Вбудовані: `wifi ssh telnet ftp web cron syslogd`; решта — на Lua, у списку з `*`.

- `list` — усі сервіси; `[ + ]` — увімкнено
- `status` — стан; не працює — `$?` = 3
- `start`, `stop`, `restart` — запустити, зупинити, перезапустити; вбудовані запам'ятовують стан
- `enable`, `disable` — чи запускати разом із пристроєм; `--now` — ще й зараз
- `log [N]` — останні N (20) рядків журналу сервісу
- `restart-policy` — чи піднімати Lua-сервіс, коли він завершився
- `add` — зробити сервіс зі скрипта, увімкнути й запустити
- `remove` — прибрати сервіс
- `reload` — перечитати `/etc/services.d`

## Параметри add

- `-u USER` — від чийого імені; типово root — тоді скрипт має лежати в `/usr`, `/etc`, `/rom` або домашній папці root
- `-s` — може показувати на екрані
- `-m` — може слухати мікрофон

Опис сервісу — `/etc/services.d/NAME`; в `exec=` можна дописати аргументи: `exec=/x.lua A "B C"`.

## Приклади

```
sudo service ftp start
sudo service add -u nilka ~/clock.lua
```

Див. також: [ps](ps.md), [crontab](crontab.md), [perm](perm.md).
