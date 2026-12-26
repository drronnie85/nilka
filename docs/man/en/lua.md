# lua

A program in Lua

```
lua [--screen] [--trust] FILE [ARG...]
lua -e CODE
lua
```

Without arguments, type code line by line.

- `-e CODE` — run one line
- `--screen` — allow it to show things on the device's screen; root only
- `--trust` — your own script, without limits or questions about permissions

Functions: `man 3 NAME`, e.g. `man 3 wifi`.

See also: [sh](sh.md), [perm](perm.md).
