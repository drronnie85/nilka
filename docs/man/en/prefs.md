# prefs

OS settings in NVS

```
prefs [list [NS]]
prefs get NS KEY
prefs set NS KEY VALUE
prefs rm NS [KEY]
prefs reset [--keep-wifi]
```

What Settings change: namespace / key pairs in a separate memory of the chip. Normally you don't touch them by hand.

- `list` — all, or those of the namespace NS; passwords are hidden
- `get`, `set`, `rm` — read / write / remove; `get` shows passwords too
- `reset` — a full reset of the device, like `reset -y`

See also: [reset](reset.md).
