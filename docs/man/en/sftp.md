# sftp

Browse another computer's directories and copy files

```
sftp [-P PORT] [-i KEY] [USER@]HOST[:DIR]
```

Commands once connected:

- `ls [-l] [PATH]`, `cd PATH`, `pwd` — files on the host
- `get [-r] PATH [LOCAL]` — copy from the host; `-r` — a directory
- `put [-r] LOCAL [PATH]` — copy to the host
- `mkdir`, `rmdir`, `rm`, `rename OLD NEW` — on the host
- `lls`, `lcd`, `lpwd` — the same on this device
- `help`, `exit`

`get`, `put`, `ls` and `rm` accept masks (`*.txt`); quote names with spaces. ^C stops copying, not the session.

Commands can also come from a file; the first error stops the rest:

```
sftp pi < commands.txt
echo 'get notes.txt' | sftp pi
```

See also: [scp](scp.md), [ssh](ssh.md).
