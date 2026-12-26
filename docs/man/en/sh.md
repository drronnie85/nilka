# sh

The shell: run a script

```
sh FILE [ARG...]
sh -c CMD [NAME [ARG...]]
```

Runs in a separate shell: its variables and `cd` do not get out. `./FILE.sh` works too.

- `-c CMD` — run one line

Pipelines, loops, variables: `man 7 language`; separately: `man if`, `man for`.

See also: [source](source.md), [lua](lua.md), [set](set.md).
