# ssh

A terminal or a command on another computer

```
ssh [-p PORT] [-i KEY] [-l USER] [-tT] [-o StrictHostKeyChecking=accept-new] [USER@]HOST [CMD...]
```

Without CMD you get a terminal. With CMD ssh only runs the command: its output can be piped on, and `$?` is its exit code (255 — no connection).

- `-p PORT` — port (22 by default)
- `-i KEY` — key file instead of `~/.ssh/id_ed25519`, `id_ecdsa` or `id_rsa`
- `-l USER` — the same as `USER@`
- `-t` — a terminal for CMD too (for `htop`, `vim`), `-T` — no terminal
- `-o StrictHostKeyChecking=accept-new` — do not ask about an unknown host; `yes` — refuse such hosts

To break a stuck session: Enter, then `~.`

On the first connection ssh shows the host key and asks whether to trust it. If the key changes later, ssh refuses to connect: the host was reinstalled or someone is intercepting the connection.

Saved hosts live in `~/.ssh/config`; the SSH app shows the same list:

```
Host pi
    HostName 192.168.1.20
    User pi
    Port 2222
    IdentityFile ~/.ssh/other
```

Host and user keys are ed25519, ecdsa (nistp256) or RSA of 2048 bits and more. A key with a passphrase takes a few seconds to unlock. There is no port forwarding.

## Examples

```
ssh pi@192.168.1.20
ssh pi
ssh pi uptime
ssh pi 'cat /var/log/syslog' | grep error
cat notes.txt | ssh pi 'cat > notes.txt'
```

See also: [scp](scp.md), [sftp](sftp.md), [ssh-keygen](ssh-keygen.md), [ssh-copy-id](ssh-copy-id.md), [screen](screen.md).
