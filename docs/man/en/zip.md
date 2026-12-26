# zip

Create a .zip archive

```
zip [-r] [-q] [-0] [-@] ARCHIVE PATH...
```

- `-r` — folders with everything in them
- `-q` — don't print the names
- `-0` — no compression
- `-@` — take the names from stdin, one per line

Names in the archive are the paths as given; absolute ones lose the leading `/`: `zip -r b /home` gives `home/...`. ARCHIVE without an extension gets `.zip`.

Files up to 1 MB are compressed, except already compressed ones (jpg, png, mp3, zip…); larger ones are stored as they are. The archive is first written to `ARCHIVE.tmp`. No Zip64: up to 4 GB and 65535 files.

## Examples

```
zip -r photos /sd/photos
find . -name '*.lua' | zip -@ scripts
```

See also: [unzip](unzip.md), [tar](tar.md).
