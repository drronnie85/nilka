# hexdump

File contents in hexadecimal

```
hexdump [-n BYTES] [-s OFFSET] [FILE]
```

Without FILE, stdin.

- `-n BYTES` — how many bytes; 512 by default, `0` is the whole file
- `-s OFFSET` — skip this many bytes from the start

## Examples

```
head -c 16 /dev/urandom | hexdump
```

See also: [base64](base64.md).
