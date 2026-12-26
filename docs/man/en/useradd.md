# useradd

Add a user

```
useradd [-G GROUP[,GROUP...]] NAME
```

Root only. Set the password afterwards: `passwd NAME`.

- `-G GROUP` — add to groups right away; `sudo` gives administrator rights

## Examples

```
sudo useradd -G sudo bob; sudo passwd bob
```

See also: [passwd](passwd.md), [usermod](usermod.md), [userdel](userdel.md).
