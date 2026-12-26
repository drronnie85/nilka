# ps

What is running

```
ps [-T]
```

User, PID, time, kind and command. Kinds: `sh` is a shell session (SSH, telnet, USB), `cmd` its command, `lua` a script; also background commands and cron.

- `-T` — FreeRTOS tasks: stack, used, spare, RAM or PSRAM

See also: [kill](kill.md), [top](top.md), [jobs](jobs.md).
