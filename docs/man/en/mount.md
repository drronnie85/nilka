# mount

Make a folder visible in another place

```
mount
mount /sd
mount [--bind] [-r | -o bind,ro] SRC DST
```

Without arguments, what is mounted where. `mount /sd` connects the card.

SRC is a folder or file on `/flash` or `/sd`, DST is the new path; nothing is copied. The folder that holds DST must exist. It is remembered in `/etc/fstab`.

- `-r`, `-o bind,ro` — read-only (this does not stop Lua `io.open`)

`mount SRC /home` moves the home folders; copy the files yourself. You can't replace `/`, `/flash`, `/sd`, `/etc`, `/tmp`.

## Examples

```
mount /sd/music /home/nilka/music
```

See also: [umount](umount.md), [df](df.md).
