# tail

Кінець файлу

```
tail [-n N | -N | -c BYTES] [-f] [FILE]
```

Типово — 10 рядків.

- `-n N`, `-N` — скільки рядків
- `-c BYTES` — скільки байтів
- `-f` — стежити за файлом; ^C — вийти

## Приклади

```
tail -f /var/log/messages
```

Див. також: [head](head.md), [less](less.md), [dmesg](dmesg.md).
