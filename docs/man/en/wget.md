# wget

Download a file

```
wget [-q] [-O FILE|-] URL...
```

The name comes from the URL, into the current folder. Messages go to stderr.

- `-O FILE` — which file to write; `-` is stdout
- `-q` — no messages

An error or a code of 400 and above gives `$?` = 1.

See also: [curl](curl.md).
