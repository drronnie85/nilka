# uniq

Drop consecutive repeats

```
uniq [-cdui] [FILE]
```

- `-c` — with the number of repeats
- `-d` — only repeated lines
- `-u` — only unique lines
- `-i` — ignore case

It only sees repeats next to each other, so use `sort` first.

## Examples

```
sort names.txt | uniq -c
```

See also: [sort](sort.md).
