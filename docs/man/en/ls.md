# ls

List the files in a folder

```
ls [-lhSr] [--color[=WHEN]] [PATH...]
```

By name, as in Linux; folder names end with `/`.

- `-l` — type and size in bytes
- `-h` — with `-l`: size in KB/MB
- `-S` — sort by size
- `-r` — reverse the order
- `--color[=WHEN]` — `auto` (default: colours only in a terminal), `always`, `never`; `--colour` is the same

Colours: folders blue, `.lua` and `.sh` green, `.link` shortcuts cyan, archives red, pictures magenta, sound light blue.

## Examples

```
ls -lh /sd
ls -S ~/screenshots
```

See also: [stat](stat.md), [du](du.md), [find](find.md).
