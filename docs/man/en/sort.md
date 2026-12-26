# sort

Sort lines

```
sort [-rnuf] [-k N] [-t SEP] [FILE...]
```

- `-n` — as numbers
- `-r` — in reverse
- `-u` — without repeats
- `-f` — ignore case
- `-k N` — by field N
- `-t SEP` — field separator

## Examples

```
du -s /sd/* | sort -rn | head -5
```

See also: [uniq](uniq.md), [cut](cut.md).
