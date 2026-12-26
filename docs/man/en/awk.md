# awk

Process text by fields

```
awk [-F SEP] [-v X=Y] 'PROGRAM' [FILE...]
```

- `-F SEP` — field separator
- `-v X=Y` — a variable for the program

The program is rules `PATTERN {ACTION}`, plus `BEGIN {}`, `END {}` and the range `A,B {}`.

- `$0`, `$1…` — the line and its fields; `NF`, `NR`, `FS`, `OFS`
- `a[k]` — arrays: `for (k in a)`, `delete`
- `if while do for` — also `next`, `exit`, `print`, `printf`
- `length substr index split` — and `sub gsub match sprintf tolower toupper int sqrt`

There is no `getline` and no redirection inside the program.

## Examples

```
df | awk 'NR > 1 {print $1, $4}'
```

See also: [sed](sed.md), [cut](cut.md).
