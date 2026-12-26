# gzip

Compress a file to .gz

```
gzip [-c] [-d] [-k] [-f] [FILE...]
```

FILE is replaced by `FILE.gz`. Without files, from stdin to stdout.

- `-d` — decompress
- `-k` — keep the original file
- `-c` — to stdout
- `-f` — overwrite an existing file

See also: [gunzip](gunzip.md), [zcat](zcat.md), [tar](tar.md).
