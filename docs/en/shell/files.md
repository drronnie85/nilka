# Files and text

[Command line](README.md) · [Українською](../../shell/files.md)

What the folders `/sd`, `/home`, `/etc` are is explained [here](README.md#folders).

## Files

| Command | Description |
|---|---|
| `ls [-lhSr] [--color[=WHEN]] [path]` | list by name (as in Linux, folders end with `/`); `-l` type and size in bytes (`-h` in KB/MB), `-S` by size, `-r` reversed; `--color` (`--colour`) is `auto` (default: colours only in a terminal), `always`, `never`: folders are blue, `.lua`/`.sh` green, `.link` shortcuts cyan, archives red, pictures magenta, sound light blue |
| `cd [dir]`, `pwd` | go to a folder (no argument: home, `-`: the previous one) / where am I |
| `hexdump [-n BYTES] [-s OFFSET] [FILE]` | the first 512 bytes by default, `-n 0` for all; without a file, stdin |
| `nano FILE` | (package `nano`: `pkg install nano`) terminal editor: arrows, PgUp/PgDn, Home/End, ^S save, ^X exit, ^K / ^U cut / paste a line, ^F find, ^G go to line |
| `lc [DIR [DIR2]]` | Lua Commander, a two-panel file manager like mc (package `lc`: `pkg install lc`; the left panel is the current folder or DIR, the right one DIR2 or `/home`): Tab panel, Enter folder / view, Space mark, F3/3 view, F4/4 edit (`$EDITOR`, or `nano` if installed), F5/5 copy, F6/6 move/rename, F7/7 new folder, F8/8 delete, F10/0/q quit; the digits are for terminals without F keys |
| `du [-s] [-a] [-h] [PATH...]`, `stat PATH...` | size in KB (`-h` readable); `stat` shows type, size, shortcut target, real path |
| `ln -s TARGET [LINK]` | a `.link` shortcut (as on the desktop; the file manager opens its target) |
| `touch`, `mkdir [-p]`, `rm [-r] [-f]`, `rmdir` | create an empty file / a folder (`-p` with the ones in between) / delete (`-r` a folder with its contents, `-f` no error if it is missing) / delete an empty folder |
| `cp [-r] FROM TO`, `cp [-r] FROM... DIR`, `mv FROM TO`, `mv FROM... DIR` | `-r` folders with everything in them; `mv` between flash and SD copies and deletes |
| `chmod`, `chown`, `umask` | only for compatibility with scripts: the file system has no modes or owners |

## Archives

| Command | Description |
|---|---|
| `zip [-r] [-q] [-0] [-@] ARCHIVE PATH...` | .zip archive: names are the paths as given (absolute ones without the leading `/`: `zip -r b /home` -> `home/...`); `-r` folders recursively, `-0` no compression, `-@` names as lines from stdin (`find ... \| zip -@ b`). Deflate for files up to 1 MB except already compressed ones (jpg png mp3 zip...); larger ones are streamed uncompressed. Writes to `ARCHIVE.tmp`, then renames; without an extension adds `.zip`. No Zip64 (up to 4 GB, 65535 files). Reads only what the user may read |
| `unzip [-l] [-t] [-o] [-q] [-d DIR] ARCHIVE [NAME...]` | unpack to `DIR` (the current folder by default); `-l` list, `-t` test (CRC), `-o` overwrite (otherwise existing files are skipped), `NAME` only these files/folders. Names with `..`, absolute ones and ones with `\` are skipped (nothing gets outside `DIR`) |
| `tar -c\|-x\|-t [-z] [-v] [-O] [-f FILE] [-C DIR] [NAME...]` | .tar / .tar.gz archive (compatible with GNU tar, long names too): `-c` create, `-x` extract, `-t` list, `-O` to stdout; without `-f`, stdin/stdout. Compression is by `-z` or the name `.gz`/`.tgz`, detected when reading. Links and names outside the folder are skipped |
| `gzip [-c] [-d] [-k] [-f] [FILE...]`, `gunzip`, `zcat` | compress / unpack `.gz`; `-k` keep the file, `-c` to stdout; without files, stdin |

## Text

| Command | Description |
|---|---|
| `cat [FILE...]` | without a file, stdin |
| `head [-n N \| -N \| -c BYTES]`, `tail [-n N \| -N \| -c BYTES] [-f]` | `tail -f` follows the file (^C to quit) |
| `wc [-lwc]` | lines / words / bytes |
| `grep [-ivncloqEFr] [-e] PAT [FILE...]` | regular expressions: `. * + ? ^ $ [...] \| \d \w \s \b \< \>`, groups and repeats `\(...\)`, `\{2,3\}`, with `-E` `(...)`, `{2,3}`; `-o` only the matches, one per line, `-F` a plain string, `-r` in folders |
| `sort [-rnuf] [-k N] [-t SEP]` | sort lines: `-r` reversed, `-n` as numbers, `-u` without repeats, `-f` ignoring case, `-k` by field N, `-t` field separator |
| `uniq [-cdui]`, `cut -f LIST [-d SEP] [-s]` / `cut -c LIST`, `tr [-d] SET1 [SET2]` | drop consecutive repeats (`-c` with a count, `-d` only repeated, `-u` only unique, `-i` ignoring case) / cut out fields or characters / replace or delete (`-d`) characters, ranges like `a-z` are fine |
| `tee [-a] FILE...` | copy the stream to files |
| `xargs [-n N] [CMD...]` | words from stdin as arguments of a command (`echo` by default) |
| `find [PATH...] [-name GLOB] [-iname] [-path] [-type f\|d] [-size +N[kM]] [-empty] [-mindepth N] [-maxdepth N] [! \| -not] [-exec CMD {} ;] [-delete] [-print]` | find files in folders by name, type (`f` file, `d` folder), size, depth; `-exec` runs a command for each (`{}` is the path), `-delete` deletes what was found |
| `seq [FIRST [STEP]] LAST`, `basename PATH [SUFFIX]`, `dirname PATH` | numbers from FIRST to LAST / the file name of a path (without SUFFIX) / the folder of a path |
| `test EXPR`, `[ EXPR ]` | `-e -f -d -s -z -n`, `= !=`, `-eq -ne -lt -le -gt -ge`, `!` |
| `true`, `false`, `read [-p PROMPT] NAME...` | `read` takes a line from the terminal (or stdin) into variables |
| `sed [-n] [-E] [-i] [-e S] S [FILE...]` | `s/re/to/[g i p N]` (`&` is the match), `p d q = y/abc/xyz/`, `a/i/c TEXT`; addresses `N`, `$`, `/re/`, `N,M`, `!`. Groups `(...)` are `\1`..`\9` in the replacement. Without `-E`, BRE: `\( \) \{ \} \+ \? \|` |
| `awk [-F SEP] [-v X=Y] 'PROG' [FILE...]` | `BEGIN/END`, `pattern {action}`, `a,b {}`; `$0 $1 NF NR FS OFS`; arrays `a[k]`, `for (k in a)`, `delete`; `if while do for`, `next exit`; `print`, `printf`; `length substr index split sub gsub match sprintf tolower toupper int sqrt ...`. No `getline` and no redirections inside |
| `printf FORMAT [ARG...]` | `%s %d %x %f %c %%`, `\n \t \e`; the format repeats while there are arguments |
| `diff [-U N] F1 F2` | unified format (coloured in a terminal); code 1 means there are differences |
| `less [FILE...]`, `more` | paging: space/b a page, j/k/↑/↓, g/G, `/` search (a Lua pattern; an invalid one is taken as text), n next, q quit (in a pipeline works like cat) |
| `rev`, `yes [TEXT]` | `yes` in a pipeline gives up to 10000 lines |
| `md5sum`, `sha256sum`, `cksum` (CRC32), `base64 [-d]` | files or stdin, bytes as they are |
| `echo [-n] [-e] TEXT... [> FILE]` | `-e` understands `\n \t \e \c` |

## Disks

| Command | Description |
|---|---|
| `df [-h]` | space on flash/sd (in 1 KB blocks; `-h` in KB/MB/GB) |
| `mkfs /sd` | format the SD card (FAT), without confirmation |
| `mount /sd`, `umount /sd` | mount / unmount the card (until restart) |
| `usbdrive` | the SD card as a USB drive ([how](#sd-card-as-a-usb-drive)) |
| `sync` | does nothing: data is written when a file is closed; for scripts from Linux |

### A folder in another place: mount

`mount` makes a folder visible at one more path without copying anything. For example, to have the music from the card in your home folder:
`mkdir ~/music; mount /sd/music /home/nilka/music`.

| Command | Description |
|---|---|
| `mount` | what is mounted where (flash, sd, every bind with rw/ro) |
| `mount [--bind] [-r \| -o bind,ro] SRC DST` | show SRC (from `/flash` or `/sd`) at the path DST; `-r` read-only. The folder that holds DST must exist. Remembered in `/etc/fstab` |
| `mount SRC /home` | move the home folders (copy the files yourself) |
| `umount DST` | remove it; `umount /home` returns the default place |

You can't replace `/`, `/flash`, `/sd`, `/etc`, `/tmp`. Note that `-r` does not stop Lua `io.open`.

### SD card as a USB drive

1. Settings → Device → Storage → SD → USB drive, or the command `usbdrive`. The device's port disappears and a disk appears on the computer.
2. Copy the files and choose "Safely remove" on the computer.
3. The device restarts and the port comes back.
