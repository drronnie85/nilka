# tar

.tar and .tar.gz archives

```
tar -c|-x|-t [-z] [-v] [-O] [-f FILE] [-C DIR] [NAME...]
```

- `-c` — create
- `-x` — extract
- `-t` — list
- `-f FILE` — the archive file; without it, stdin/stdout
- `-z` — compress with gzip; the names `.gz` and `.tgz` turn it on, and it is detected when reading
- `-C DIR` — go to DIR first
- `-v` — print the names
- `-O` — extract to stdout

Compatible with GNU tar, long names too. Links and names outside the folder are skipped.

## Examples

```
tar -czf work.tgz ~/work
tar -xf work.tgz -C /tmp
```

See also: [gzip](gzip.md), [zip](zip.md).
