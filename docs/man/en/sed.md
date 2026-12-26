# sed

Edit text by rules

```
sed [-n] [-E] [-i] [-e SCRIPT] SCRIPT [FILE...]
```

- `-n` — print only what `p` says
- `-E` — extended expressions: `( ) { } + ? |` without `\`
- `-i` — change the files themselves
- `-e SCRIPT` — several rules

## Rules

- `s/RE/TO/` — replace; at the end `g` is all matches, `i` ignores case, `p` prints, a number is only the Nth; in TO `&` is the match, `\1`..`\9` are groups
- `p`, `d`, `q`, `=` — print, delete, quit, line number
- `y/abc/xyz/` — replace characters
- `a TEXT`, `i TEXT`, `c TEXT` — add after, before, replace the line

An address goes before the rule: `N`, `$` (the last), `/RE/`, `N,M`; `!` means all except.

## Examples

```
sed 's/foo/bar/g' a.txt
sed -n '10,20p' a.txt
```

See also: [grep](grep.md), [awk](awk.md).
