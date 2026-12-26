# history

Previous commands

```
history [N]
history -c
```

N shows only the last ones. It is saved in `$HISTFILE`, `~/.sh_history` by default; a line that starts with a space is not.

- `-c` — clear

To repeat: `!!` the previous one, `!N` by number, `!-N` the Nth from the end, `!ech` the last one starting with `ech`, `!$` the last word of the previous one. Search with Ctrl+R.
