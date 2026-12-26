# sudo

Run a command as root

```
sudo [-u USER] CMD...
sudo -s
sudo -k
```

The password is your own, remembered in the session for 5 minutes. Allowed are members of the group `sudo` and those listed in `/etc/sudoers` or `/etc/sudoers.d/`.

- `-u USER` — as USER
- `-s` — a root shell until `exit`
- `-k` — forget the password

The redirection `>` is done by your own shell, without root rights. So write: `sudo sh -c 'echo ... >> /etc/FILE'`.

## Without a password

A line in `/etc/sudoers`: the first word is a name or `%group`; with `NOPASSWD:` no password is asked. The other fields are not parsed: the line allows everything.

```
nilka ALL=(ALL) NOPASSWD: ALL
```

See also: [su](su.md), [usermod](usermod.md).
