# reset

Return the device to the initial state

```
reset [-k] [-y] [-r] [-n] [-v]
```

Erases apps with their data, all users and **everything in `/home`**, settings and logs, on the card and in the internal memory. Music, photos and the rest of the card's root and `/flash/lua` are kept. Make a copy first: `backup`.

- `-k` — keep the WiFi networks
- `-n` — only show what would be erased
- `-y` — don't ask
- `-r` — restart at the end (5 s after a message)
- `-v` — show every step; always on from Settings

`$?`: 0 done, 1 cancelled, 2 wrong arguments.

See also: [backup](backup.md), [mkfs](mkfs.md).
