# cut

Cut out fields or characters

```
cut -f LIST [-d SEP] [-s] [FILE...]
cut -c LIST [FILE...]
```

- `-f LIST` — fields: `1,3-5,7-`
- `-d SEP` — field separator; tab by default
- `-s` — skip lines without the separator
- `-c LIST` — characters

## Examples

```
cut -d: -f1 /etc/passwd
```

See also: [awk](awk.md), [tr](tr.md).
