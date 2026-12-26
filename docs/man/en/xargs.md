# xargs

Words from stdin as command arguments

```
xargs [-n N] [COMMAND [ARG...]]
```

Without COMMAND, `echo`.

- `-n N` — at most N words per run

## Examples

```
find . -name '*.tmp' | xargs rm
```

See also: [find](find.md).
