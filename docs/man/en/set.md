# set

Shell modes and script parameters

```
set [-eux] [+eux] [-o NAME] [-- ARG...]
```

- `-e` — exit on the first failed command
- `-u` — an unset variable is an error
- `-x` — print every command before running it
- `+e`, `+u`, `+x` — turn off
- `-o` — show the state of the modes
- `-- ARG...` — replace `$1`, `$2`…

`-e` ignores the conditions of `if` and `while` and the left part of `&&` and `||`.

See also: [sh](sh.md), [trap](trap.md).
