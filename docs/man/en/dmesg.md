# dmesg

System log

```
dmesg [-c] [-p] [-w] [-D|-E]
```

Since the last start, with the time since startup in seconds.

- `-c` — show and clear
- `-p` — the last lines before the previous reset (not after power-off)
- `-w` — follow new ones; ^C to quit
- `-E`, `-D` — print the log to the USB port too / stop

Files: `/var/log/messages` is the same including previous starts (above 256 KB it moves to `messages.1`); `/var/log/crash.log` holds crash reports.

See also: [tail](tail.md).
