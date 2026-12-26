# screen

A session that survives a lost connection

```
screen [-S NAME] [-d -m] [CMD...]
screen -ls
screen [-d] -r [ID|NAME]
screen -d ID
screen -k ID
```

The shell or CMD keeps working on the device even when SSH or telnet breaks.

- `-S NAME` — name the session
- `-ls` — list
- `-r` — connect; shows the last 16 KB of output
- `-d -r ID` — take it from another terminal
- `-d ID` — detach
- `-k ID` — end it
- `-d -m CMD` — start it detached

Keys: Ctrl-A d detach, Ctrl-A k end, Ctrl-A a send Ctrl-A itself. At most four per device; everyone sees their own, root sees all.

See also: [nohup](nohup.md), [jobs](jobs.md).
