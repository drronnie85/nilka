# grep

Find lines that match a pattern

```
grep [-ivncloqEFr] [-e] PATTERN [FILE...]
```

- `-i` — ignore case
- `-v` — lines without a match
- `-n` — with line numbers
- `-c` — only the count
- `-l` — only file names
- `-o` — only the matches, one per line
- `-q` — print nothing, only set `$?`
- `-E` — extended expressions: `(...)`, `{2,3}` without `\`
- `-F` — PATTERN is plain text
- `-r` — search in folders
- `-e PATTERN` — a pattern that starts with `-`

Regular expressions: `. * + ? ^ $ [...] | \d \w \s \b \< \>`, groups and repeats are `\(...\)`, `\{2,3\}`.

`$?`: 0 found, 1 not found.

## Examples

```
dmesg | grep -i wifi
grep -rn "TODO" ~/work
```

See also: [sed](sed.md), [awk](awk.md), [find](find.md).
