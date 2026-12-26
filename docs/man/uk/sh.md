# sh

Оболонка: виконати скрипт

```
sh FILE [ARG...]
sh -c CMD [NAME [ARG...]]
```

Працює в окремій оболонці: її змінні й `cd` назовні не виходять. Можна й просто `./FILE.sh`.

- `-c CMD` — виконати один рядок

Конвеєри, цикли, змінні — `man 7 language`; окремо — `man if`, `man for`.

Див. також: [source](source.md), [lua](lua.md), [set](set.md).
