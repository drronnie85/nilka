# man

Help

```
man [1|3|7] NAME
man -k WORD
```

The pages of commands are in the package `man`: `sudo pkg install man`. Installed packages add the pages of their own commands. Without a page there is a short hint: `COMMAND --help` or `help`.

- `1` — shell commands
- `3` — Lua: `man ui.ask`, `man 3 wifi`
- `7` — topics: `man cron`, `man 7 language`, hardware
- `-k WORD` — which pages mention WORD

Without a number it shows the first section that has something and hints at the others below. The language is the system one; if there is no translation, whatever exists. A long page opens in `less`.

Page files: `/usr/share/man/LANGUAGE/COMMAND.md`.

See also: [help](help.md), [less](less.md), [pkg](pkg.md).
