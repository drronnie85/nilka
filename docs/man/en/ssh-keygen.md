# ssh-keygen

Create a key to log in without a password

```
ssh-keygen [-f FILE] [-C COMMENT] [-N PASSPHRASE]
ssh-keygen -p [-f FILE]
ssh-keygen -y [-f FILE]
ssh-keygen -l [-f FILE]
ssh-keygen -R HOST
```

Without options it creates an ed25519 key: `~/.ssh/id_ed25519` (private, never share it) and `~/.ssh/id_ed25519.pub` (public). An existing key is never overwritten.

- `-f FILE` — another file
- `-C COMMENT` — a label instead of `USER@DEVICE`
- `-N PASSPHRASE` — protect it right away (it stays in the command history; `-p` afterwards is better)
- `-p` — set, change or remove the passphrase
- `-y` — show the public key
- `-l` — show the fingerprint
- `-R HOST` — forget the host key (when the host was reinstalled); for a port other than 22 — `'[HOST]:PORT'`

A key from your computer works too: ed25519, ecdsa (nistp256) or RSA of 2048 bits and more, with or without a passphrase. Convert the old format
(`BEGIN RSA PRIVATE KEY`) on the computer first: `ssh-keygen -p -f FILE`.

See also: [ssh-copy-id](ssh-copy-id.md), [ssh](ssh.md).
