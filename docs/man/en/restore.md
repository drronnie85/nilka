# restore

Restore from a backup

```
restore [-y] [-r] [-n] FILE [PATH...]
restore -l FILE [PATH...]
```

Without PATH it is a **full replacement**: the archive is checked, the device is reset, then files and settings return. Everything made after the copy is lost. With PATH, only these files or folders, the rest is not touched. Root only.

FILE without a path is also looked for in the backup folder.

- `-l` — what is inside
- `-n` — only show
- `-y` — don't ask
- `-r` — restart at the end

`$?`: 0 done, 1 an error, cancelled or some files were skipped, 2 wrong arguments.

## Examples

```
sudo restore nilka-knob-20261217-030000.zip /home/nilka/notes.txt
```

See also: [backup](backup.md), [reset](reset.md).
