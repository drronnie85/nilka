# awk

Обробка тексту за полями

```
awk [-F SEP] [-v X=Y] 'PROGRAM' [FILE...]
```

- `-F SEP` — роздільник полів
- `-v X=Y` — змінна для програми

Програма — правила `ШАБЛОН {ДІЯ}`; ще `BEGIN {}`, `END {}` і діапазон `A,B {}`.

- `$0`, `$1…` — рядок і його поля; `NF`, `NR`, `FS`, `OFS`
- `a[k]` — масиви: `for (k in a)`, `delete`
- `if while do for` — також `next`, `exit`, `print`, `printf`
- `length substr index split` — а ще `sub gsub match sprintf tolower toupper int sqrt`

Немає `getline` і перенаправлень усередині програми.

## Приклади

```
df | awk 'NR > 1 {print $1, $4}'
```

Див. також: [sed](sed.md), [cut](cut.md).
