# ssh

Термінал або команда на іншому комп'ютері

```
ssh [-p PORT] [-i KEY] [-l USER] [-tT] [-o StrictHostKeyChecking=accept-new] [USER@]HOST [CMD...]
```

Без CMD — термінал, з CMD — лише виконати команду: її вивід можна передати далі, а `$?` — її код завершення (255 — не з'єдналося).

- `-p PORT` — порт (типово 22)
- `-i KEY` — файл ключа замість `~/.ssh/id_ed25519`
- `-l USER` — те саме, що `USER@`
- `-t` — термінал і для CMD (для `htop`, `vim`), `-T` — без термінала
- `-o StrictHostKeyChecking=accept-new` — не питати про незнайомий хост; `yes` — таким відмовляти

Обірвати завислий сеанс: Enter, потім `~.`

На першому з'єднанні ssh покаже ключ хоста й спитає, чи довіряти. Якщо потім ключ зміниться, ssh відмовиться з'єднуватись: хост перевстановили або хтось перехоплює зв'язок.

Збережені хости — у `~/.ssh/config`; їх же показує застосунок SSH:

```
Host pi
    HostName 192.168.1.20
    User pi
    Port 2222
    IdentityFile ~/.ssh/other
```

Ключі хоста й користувача — ed25519 або ecdsa (nistp256). RSA, ключі з паролем і пересилання портів не підтримуються.

## Приклади

```
ssh pi@192.168.1.20
ssh pi
ssh pi uptime
ssh pi 'cat /var/log/syslog' | grep error
cat notes.txt | ssh pi 'cat > notes.txt'
```

Див. також: [ssh-keygen](ssh-keygen.md), [ssh-copy-id](ssh-copy-id.md), [screen](screen.md).
