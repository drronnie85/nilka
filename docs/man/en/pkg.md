# pkg

Install, upgrade and remove packages

```
pkg update
pkg search [WORD]
pkg install [-f] [--nodeps] [--root] NAME|FILE.zip...
pkg upgrade [--root] [NAME...]
pkg remove|purge [-f] NAME...
pkg autoremove
pkg list
pkg info NAME|FILE.zip
pkg files NAME
pkg owner PATH
pkg sources
pkg source add|rm URL
```

Only root can install and remove.

- `update` — update the list of what the catalogues have
- `search` — search; `[i]` installed, `[u]` a newer version is available
- `install` — install or upgrade with dependencies; from a catalogue, sha256 is checked
- `upgrade` — upgrade everything or only NAME
- `remove` — remove, keep the app's data
- `purge` — remove together with the data of all users
- `autoremove` — remove libraries nothing needs any more
- `list`, `info`, `files`, `owner` — installed ones / description / the package's files / whose file it is
- `sources`, `source add|rm` — catalogues; stored in `/etc/pkg/sources.list`

## Options

- `-f` — `install`: the same or an older version, or without the required hardware; `remove`: even if other packages need it
- `--nodeps` — without dependencies
- `--root` — agree to services running as root without a question

Before installing, `pkg` shows the permissions the package asks for, and on upgrade only the new ones. It asks separately about services running as root: such a service can do anything.

## Examples

```
sudo pkg install lc
```

See also: [perm](perm.md), [service](service.md).
