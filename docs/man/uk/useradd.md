# useradd

Додати користувача

```
useradd [-G GROUP[,GROUP...]] NAME
```

Лише для root. Пароль — потім: `passwd NAME`.

- `-G GROUP` — одразу додати до груп; `sudo` — право адміністратора

## Приклади

```
sudo useradd -G sudo bob; sudo passwd bob
```

Див. також: [passwd](passwd.md), [usermod](usermod.md), [userdel](userdel.md).
