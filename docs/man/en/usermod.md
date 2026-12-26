# usermod

Change groups or lock a user

```
usermod -aG GROUP[,GROUP...] USER
usermod -rG GROUP[,GROUP...] USER
usermod -L USER
usermod -U USER
```

Root only.

- `-aG` — add to groups
- `-rG` — remove from groups
- `-L` — forbid login
- `-U` — allow it again

See also: [useradd](useradd.md), [groups](groups.md).
