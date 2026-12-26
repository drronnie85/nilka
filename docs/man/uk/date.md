# date

Дата й час

```
date [+FORMAT]
date -s "YYYY-MM-DD HH:MM[:SS]"
```

Формат — як у strftime. Якщо час не синхронізовано, про це попереджає.

- `-s` — поставити час

## Приклади

```
date +%H:%M
```

Див. також: [timedatectl](timedatectl.md), [ntpdate](ntpdate.md), [cal](cal.md).
