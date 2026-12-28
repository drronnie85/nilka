# backup

Back up the device

```
backup [-i PATH] [-x PATTERN] [-k N] [-n] [-v] [-q] [FILE]
backup -l
```

Users, home folders, apps, services and settings go into one `.zip` file. Without FILE it is `/sd/backup/nilka-NAME-DATE-TIME.zip`, without a card in `/flash/backup`. Root only.

- `-i PATH` — add a file or folder from `/sd` or `/flash`; can be repeated
- `-x PATTERN` — skip by mask: `-x '*.gif'`; can be repeated
- `-k N` — keep the N newest copies, delete the older ones
- `-n` — only show what would be saved
- `-v` — show every step and file; always on from Settings
- `-q` — print only errors
- `-l` — list the copies

The archive holds WiFi passwords, SSH keys and password hashes: keep it safe.

`$?`: 0 done, 1 an error or some files were skipped, 2 wrong arguments.

## Examples

```
sudo backup -k 7
```

See also: [restore](restore.md), [crontab](crontab.md).
