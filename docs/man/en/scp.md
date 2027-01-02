# scp

Copy files between this device and another computer over SSH

```
scp [-rq] [-P PORT] [-i KEY] [USER@]HOST:PATH... DIR
scp [-rq] [-P PORT] [-i KEY] FILE... [USER@]HOST:[PATH]
```

One side is on the host (`HOST:PATH`), the other on this device. A host path that does not start with `/` is relative to the home directory.

- `-r` — directories with everything in them
- `-q` — do not show progress
- `-P PORT` — port (capital letter; 22 by default)
- `-i KEY` — key file
- `-o StrictHostKeyChecking=accept-new` — do not ask about an unknown host

Quote a mask for files on the host: `'pi:*.txt'`. ^C stops copying; the unfinished file stays.
File times and modes are not kept, links to directories are skipped.

## Examples

```
scp pi@192.168.1.20:notes.txt .
scp photo.jpg pi:Pictures/
scp -r pi:music /sd/
scp 'pi:logs/*.log' /tmp
```

See also: [sftp](sftp.md), [ssh](ssh.md).
