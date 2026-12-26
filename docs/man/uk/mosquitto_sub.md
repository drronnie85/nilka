# mosquitto_sub

Отримувати повідомлення MQTT

```
mosquitto_sub [-h HOST] [-p PORT] [-u USER] [-P PASS] -t TOPIC... [-v] [-C N] [-W SEC] [-q QOS]
```

- `-h HOST`, `-p PORT` — брокер; типово `localhost`, 1883
- `-u USER`, `-P PASS` — вхід
- `-i ID` — ім'я клієнта
- `-t TOPIC` — топік; можна кілька `-t` і маски `+`, `#`
- `-v` — друкувати й топік
- `-C N` — вийти після N повідомлень
- `-W SEC` — вийти через стільки секунд
- `-q QOS` — 0, 1 або 2

Див. також: [mosquitto_pub](mosquitto_pub.md).
