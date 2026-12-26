# tee

Copy a stream to files

```
tee [-a] [FILE...]
```

Writes stdin both to every FILE and to stdout.

- `-a` — append instead of replacing

## Examples

```
ps | tee ps.txt | wc -l
```
