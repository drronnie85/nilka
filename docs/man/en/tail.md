# tail

The end of a file

```
tail [-n N | -N | -c BYTES] [-f] [FILE]
```

10 lines by default.

- `-n N`, `-N` — how many lines
- `-c BYTES` — how many bytes
- `-f` — follow the file; ^C to quit

## Examples

```
tail -f /var/log/messages
```

See also: [head](head.md), [less](less.md), [dmesg](dmesg.md).
