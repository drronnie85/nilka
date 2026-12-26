# crontab

Команди за розкладом

```
crontab [-l]
crontab FILE
crontab -
crontab -r
```

Лише для root.

- `-l` — показати таблицю (типово)
- `FILE` — замінити таблицю файлом
- `-` — замінити введеним; кінець — Ctrl+D
- `-r` — стерти

## Таблиця /etc/crontab

```
# MIN HOUR DAY MONTH WEEKDAY COMMAND
0 3 * * *     backup -q -k 7
*/10 * * * *  lua /home/root/bin/weather.lua > /tmp/weather.txt
0 8 * * 1-5   echo "good morning" >> /home/log.txt
@reboot       wifi on
```

Час: `*`, `1,5`, `1-5`, `*/15`; неділя — 0 або 7. Замість п'яти полів — `@reboot`, `@hourly`, `@daily`, `@weekly`, `@monthly`, `@yearly`. `NAME=VALUE` — змінна для команд, `#` — коментар.

Команда — фонова оболонка від root у `/`, її вивід — у `dmesg`. Годинник має бути синхронізований; `@reboot` спрацьовує через 3 с після старту. Таблиця перечитується щохвилини. Вимкнути розклад — `service cron stop`.

Див. також: [service](service.md), [date](date.md).
