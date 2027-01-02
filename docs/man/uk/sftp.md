# sftp

Ходити папками іншого комп'ютера й копіювати файли

```
sftp [-P PORT] [-i KEY] [USER@]HOST[:DIR]
```

Команди після з'єднання:

- `ls [-l] [PATH]`, `cd PATH`, `pwd` — файли на хості
- `get [-r] PATH [LOCAL]` — забрати з хоста; `-r` — папку
- `put [-r] LOCAL [PATH]` — покласти на хост
- `mkdir`, `rmdir`, `rm`, `rename OLD NEW` — на хості
- `lls`, `lcd`, `lpwd` — те саме на пристрої
- `help`, `exit`

`get`, `put`, `ls` і `rm` розуміють маски (`*.txt`), імена з пробілами — в лапках. ^C спиняє копіювання, не сеанс.

Команди можна подати й з файлу — перша помилка зупинить решту:

```
sftp pi < commands.txt
echo 'get notes.txt' | sftp pi
```

Див. також: [scp](scp.md), [ssh](ssh.md).
