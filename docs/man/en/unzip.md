# unzip

Unpack a .zip archive

```
unzip [-l] [-t] [-o] [-q] [-d DIR] ARCHIVE [NAME...]
```

NAME unpacks only these files or folders. Existing files are skipped.

- `-d DIR` — where to; the current folder by default
- `-l` — only list
- `-t` — test the archive (CRC)
- `-o` — overwrite existing files
- `-q` — don't print the names

Names with `..`, absolute ones and ones with `\` are skipped: nothing gets outside DIR.

See also: [zip](zip.md).
