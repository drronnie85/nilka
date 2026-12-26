# gzip

Стиснути файл у .gz

```
gzip [-c] [-d] [-k] [-f] [FILE...]
```

FILE замінюється на `FILE.gz`. Без файлів — зі stdin у stdout.

- `-d` — розпакувати
- `-k` — лишити початковий файл
- `-c` — у stdout
- `-f` — перезаписати наявний

Див. також: [gunzip](gunzip.md), [zcat](zcat.md), [tar](tar.md).
