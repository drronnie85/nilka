# mount

Показати папку ще й в іншому місці

```
mount
mount /sd
mount [--bind] [-r | -o bind,ro] SRC DST
```

Без аргументів — що де змонтовано. `mount /sd` — підключити картку.

SRC — папка чи файл з `/flash` або `/sd`, DST — новий шлях; нічого не копіюється. Папка, де лежить DST, має існувати. Запам'ятовується в `/etc/fstab`.

- `-r`, `-o bind,ro` — лише читання (Lua `io.open` це не зупиняє)

`mount SRC /home` переносить домашні папки; файли скопіюйте самі. Не можна підмінити `/`, `/flash`, `/sd`, `/etc`, `/tmp`.

## Приклади

```
mount /sd/music /home/nilka/music
```

Див. також: [umount](umount.md), [df](df.md).
