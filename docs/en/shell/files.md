# Files and text

[Command line](README.md) · [Українською](../../shell/files.md)

What the folders `/sd`, `/home`, `/etc` are is explained [here](README.md#folders).

## Files

| Command | Description |
|---|---|
| [`ls`](../../man/en/ls.md) | list the files in a folder |
| [`cd`](../../man/en/cd.md) | go to a folder |
| [`pwd`](../../man/en/pwd.md) | show the current folder |
| [`hexdump`](../../man/en/hexdump.md) | file contents in hexadecimal |
| `nano` | text editor; a separate package: `sudo pkg install nano` |
| `lc` | two-panel file manager like mc; a separate package: `sudo pkg install lc` |
| [`du`](../../man/en/du.md) | how much space a folder takes |
| [`stat`](../../man/en/stat.md) | details of a file |
| [`ln`](../../man/en/ln.md) | create a shortcut |
| [`touch`](../../man/en/touch.md) | create an empty file |
| [`mkdir`](../../man/en/mkdir.md) | create a folder |
| [`rm`](../../man/en/rm.md) | delete files and folders |
| [`rmdir`](../../man/en/rmdir.md) | delete an empty folder |
| [`cp`](../../man/en/cp.md) | copy files |
| [`mv`](../../man/en/mv.md) | move or rename |
| [`chmod`](../../man/en/chmod.md) | only for compatibility: there are no file modes |
| [`chown`](../../man/en/chown.md) | only for compatibility: files have no owners |
| [`umask`](../../man/en/umask.md) | only for compatibility: there are no file modes |

## Archives

| Command | Description |
|---|---|
| [`zip`](../../man/en/zip.md) | create a .zip archive |
| [`unzip`](../../man/en/unzip.md) | unpack a .zip archive |
| [`tar`](../../man/en/tar.md) | .tar and .tar.gz archives |
| [`gzip`](../../man/en/gzip.md) | compress a file to .gz |
| [`gunzip`](../../man/en/gunzip.md) | unpack .gz |
| [`zcat`](../../man/en/zcat.md) | show the contents of a .gz file |

## Text

| Command | Description |
|---|---|
| [`cat`](../../man/en/cat.md) | show a file |
| [`head`](../../man/en/head.md) | the beginning of a file |
| [`tail`](../../man/en/tail.md) | the end of a file |
| [`wc`](../../man/en/wc.md) | count lines, words and bytes |
| [`grep`](../../man/en/grep.md) | find lines that match a pattern |
| [`sort`](../../man/en/sort.md) | sort lines |
| [`uniq`](../../man/en/uniq.md) | drop consecutive repeats |
| [`cut`](../../man/en/cut.md) | cut out fields or characters |
| [`tr`](../../man/en/tr.md) | replace or delete characters |
| [`tee`](../../man/en/tee.md) | copy a stream to files |
| [`xargs`](../../man/en/xargs.md) | words from stdin as command arguments |
| [`find`](../../man/en/find.md) | find files |
| [`seq`](../../man/en/seq.md) | print a sequence of numbers |
| [`basename`](../../man/en/basename.md) | the file name of a path |
| [`dirname`](../../man/en/dirname.md) | the folder of a path |
| [`test`](../../man/en/test.md) | check a condition |
| [`true`](../../man/en/true.md) | exit successfully |
| [`false`](../../man/en/false.md) | exit with a failure |
| [`read`](../../man/en/read.md) | read a line into variables |
| [`sed`](../../man/en/sed.md) | edit text by rules |
| [`awk`](../../man/en/awk.md) | process text by fields |
| [`printf`](../../man/en/printf.md) | formatted printing |
| [`diff`](../../man/en/diff.md) | compare two files |
| [`less`](../../man/en/less.md) | page through text |
| [`more`](../../man/en/more.md) | the same as `less` |
| [`rev`](../../man/en/rev.md) | lines backwards |
| [`yes`](../../man/en/yes.md) | repeat a text |
| [`md5sum`](../../man/en/md5sum.md) | MD5 checksum |
| [`sha256sum`](../../man/en/sha256sum.md) | SHA-256 checksum |
| [`cksum`](../../man/en/cksum.md) | CRC-32 checksum |
| [`base64`](../../man/en/base64.md) | encode in base64 |
| [`echo`](../../man/en/echo.md) | print text |

## Disks

| Command | Description |
|---|---|
| [`df`](../../man/en/df.md) | free disk space |
| [`mkfs`](../../man/en/mkfs.md) | format the SD card |
| [`mount`](../../man/en/mount.md) | make a folder visible in another place |
| [`umount`](../../man/en/umount.md) | remove a mount |
| [`usbdrive`](../../man/en/usbdrive.md) | the SD card as a USB drive |
| [`sync`](../../man/en/sync.md) | does nothing: the data is already written |

### A folder in another place: mount

`mount` makes a folder visible at one more path without copying anything. For example, to have the music from the card in your home folder:
`mkdir ~/music; mount /sd/music /home/nilka/music`.

It is remembered in `/etc/fstab`; `umount /home/nilka/music` removes it. Read-only is `-r`, moving the home folders is `mount SRC /home`:
see [`mount`](../../man/en/mount.md).

You can't replace `/`, `/flash`, `/sd`, `/etc`, `/tmp`. Note that `-r` does not stop Lua `io.open`.

### SD card as a USB drive

1. Settings → Device → Storage → SD → USB drive, or the command `usbdrive`. The device's port disappears and a disk appears on the computer.
2. Copy the files and choose "Safely remove" on the computer.
3. The device restarts and the port comes back.
