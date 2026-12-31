# ssh-keygen

Create a key to log in without a password

```
ssh-keygen [-f FILE] [-C COMMENT]
ssh-keygen -y [-f FILE]
ssh-keygen -l [-f FILE]
ssh-keygen -R HOST
```

Without options it creates an ed25519 key: `~/.ssh/id_ed25519` (private, never share it) and `~/.ssh/id_ed25519.pub` (public). An existing key is never overwritten.

- `-f FILE` — another file
- `-C COMMENT` — a label instead of `USER@DEVICE`
- `-y` — show the public key
- `-l` — show the fingerprint
- `-R HOST` — forget the host key (when the host was reinstalled); for a port other than 22 — `'[HOST]:PORT'`

A key from your computer works too if it is ed25519 or ecdsa (nistp256) and has no passphrase.

See also: [ssh-copy-id](ssh-copy-id.md), [ssh](ssh.md).
