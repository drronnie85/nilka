# usermod

Змінити групи або заблокувати користувача

```
usermod -aG GROUP[,GROUP...] USER
usermod -rG GROUP[,GROUP...] USER
usermod -L USER
usermod -U USER
```

Лише для root.

- `-aG` — додати до груп
- `-rG` — прибрати з груп
- `-L` — заборонити вхід
- `-U` — знову дозволити

Див. також: [useradd](useradd.md), [groups](groups.md).
