# tr

Replace or delete characters

```
tr [-d] SET1 [SET2]
```

Reads stdin: each character from SET1 becomes the matching one from SET2. Ranges like `a-z` and `\n`, `\t` are fine.

- `-d` — delete the characters in SET1

## Examples

```
echo hello | tr a-z A-Z
```

See also: [sed](sed.md), [cut](cut.md).
