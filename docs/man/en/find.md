# find

Find files

```
find [PATH...] [CONDITION...] [ACTION]
```

Without PATH, in the current folder; without conditions, everything.

## Conditions

- `-name GLOB`, `-iname GLOB` — name by mask; `-iname` ignores case
- `-path GLOB` — the whole path by mask
- `-type f|d` — file or folder
- `-size [+-]N[kM]` — size: `+1M` is larger than 1 MB
- `-empty` — empty ones
- `-mindepth N`, `-maxdepth N` — depth
- `!`, `-not` — the opposite

## Actions

- `-print` — print the path (default)
- `-exec CMD {} ;` — run CMD for each one, `{}` is the path
- `-delete` — delete what was found

## Examples

```
find /sd -iname '*.jpg' -size +1M
find ~ -name '*.tmp' -delete
```

See also: [grep](grep.md), [xargs](xargs.md), [ls](ls.md).
