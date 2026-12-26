# date

Date and time

```
date [+FORMAT]
date -s "YYYY-MM-DD HH:MM[:SS]"
```

The format is as in strftime. It warns if the time is not synchronized.

- `-s` — set the time

## Examples

```
date +%H:%M
```

See also: [timedatectl](timedatectl.md), [ntpdate](ntpdate.md), [cal](cal.md).
