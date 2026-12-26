# perm

App permissions

```
perm [-u USER] [APP]
perm allow|deny|ask APP PERMISSION...
perm forget APP
perm dev [DIR [off]]
```

Without arguments, all apps and answers; `perm APP` shows what the app asks for and why. APP is a package name or the path of a script.

- `allow`, `deny`, `ask` — allow / deny / ask again
- `forget` — forget all answers
- `dev [DIR [off]]` — a development folder: a changed script from there does not ask again; `off` removes it, without DIR it lists them
- `-u USER` — another user's answers

Permissions: `net` is the network, `files` files outside its own folder, `wifi` looking for networks, `mic` the microphone, `ble` Bluetooth, `pins` pins and the extension module, `shell` commands; packages can add their own. `'*'` is full trust.

## Examples

```
perm allow airalert net
```

See also: [pkg](pkg.md), [lua](lua.md).
