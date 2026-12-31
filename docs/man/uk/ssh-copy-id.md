# ssh-copy-id

Входити на хост без пароля

```
ssh-copy-id [-p PORT] [-i KEY] [USER@]HOST
```

Дописує ваш відкритий ключ у `~/.ssh/authorized_keys` на HOST. Пароль спитає ще один раз. Повторний запуск нічого не дублює.

```
ssh-keygen
ssh-copy-id pi@192.168.1.20
```

Див. також: [ssh-keygen](ssh-keygen.md), [ssh](ssh.md).
