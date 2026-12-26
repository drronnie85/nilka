# picocom

Serial port terminal

```
picocom [-b BAUD] [-e] [-c cr|lf|crlf] [--rx PIN] [--tx PIN] [/dev/ttyS2] [BAUD]
```

What is received goes to the screen, keys go to the port. Exit with Ctrl-A Ctrl-X or ^C; Ctrl-A Ctrl-A sends Ctrl-A itself.

- `-b BAUD` — speed; 115200 by default
- `-e` — show what you type too
- `-c MODE` — what Enter sends; `cr` by default
- `--rx PIN`, `--tx PIN` — other pins; required on the Knob, which has none of its own

See also: [ext](ext.md).
