# picocom

Термінал послідовного порту

```
picocom [-b BAUD] [-e] [-c cr|lf|crlf] [--rx PIN] [--tx PIN] [/dev/ttyS2] [BAUD]
```

Прийняте — на екран, клавіші — у порт. Вихід — Ctrl-A Ctrl-X або ^C; Ctrl-A Ctrl-A надсилає сам Ctrl-A.

- `-b BAUD` — швидкість; типово 115200
- `-e` — показувати й те, що вводите
- `-c MODE` — що надсилає Enter; типово `cr`
- `--rx PIN`, `--tx PIN` — інші піни; на Knob обов'язково — своїх він не має

Див. також: [ext](ext.md).
