# crontab

Commands on a schedule

```
crontab [-l]
crontab FILE
crontab -
crontab -r
```

Root only.

- `-l` — show the table (default)
- `FILE` — replace the table with a file
- `-` — replace it with what you type; Ctrl+D ends
- `-r` — erase

## The table /etc/crontab

```
# MIN HOUR DAY MONTH WEEKDAY COMMAND
0 3 * * *     backup -q -k 7
*/10 * * * *  lua /home/root/bin/weather.lua > /tmp/weather.txt
0 8 * * 1-5   echo "good morning" >> /home/log.txt
@reboot       wifi on
```

Time: `*`, `1,5`, `1-5`, `*/15`; Sunday is 0 or 7. Instead of the five fields: `@reboot`, `@hourly`, `@daily`, `@weekly`, `@monthly`, `@yearly`. `NAME=VALUE` sets a variable for the commands, `#` is a comment.

A command is a background shell started in `/` as root, its output goes to `dmesg`. The clock must be synchronized; `@reboot` runs 3 s after startup. The table is reread every minute. To turn the schedule off: `service cron stop`.

See also: [service](service.md), [date](date.md).
