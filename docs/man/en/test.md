# test

Check a condition

```
test EXPR
[ EXPR ]
```

Prints nothing: the answer is in `$?` (0 yes, 1 no).

- `-e FILE` — exists
- `-f FILE`, `-d FILE` — is a file / a folder
- `-s FILE` — is not empty
- `-z STR`, `-n STR` — the string is empty / not empty
- `A = B`, `A != B` — the strings are equal / different
- `A -eq B` — the numbers are equal; also `-ne -lt -le -gt -ge`
- `!` — the opposite
- `-a`, `-o` — and / or

## Examples

```
[ -f ~/.profile ] && echo yes
```

See also: [expr](expr.md), [sh](sh.md).
