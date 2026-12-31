# ssh-copy-id

Log in to a host without a password

```
ssh-copy-id [-p PORT] [-i KEY] [USER@]HOST
```

Adds your public key to `~/.ssh/authorized_keys` on HOST. It asks for the password one more time. Running it again adds nothing twice.

```
ssh-keygen
ssh-copy-id pi@192.168.1.20
```

See also: [ssh-keygen](ssh-keygen.md), [ssh](ssh.md).
