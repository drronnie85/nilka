# hexdump

Вміст файлу шістнадцятковими числами

```
hexdump [-n BYTES] [-s OFFSET] [FILE]
```

Без FILE — stdin.

- `-n BYTES` — скільки байтів; типово 512, `0` — увесь файл
- `-s OFFSET` — пропустити стільки байтів від початку

## Приклади

```
head -c 16 /dev/urandom | hexdump
```

Див. також: [base64](base64.md).
