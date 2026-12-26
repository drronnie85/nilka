# mosquitto_pub

Надіслати повідомлення MQTT

```
mosquitto_pub [-h HOST] [-p PORT] [-u USER] [-P PASS] -t TOPIC (-m MSG | -s | -n) [-q QOS] [-r]
```

- `-h HOST`, `-p PORT` — брокер; типово `localhost`, 1883
- `-u USER`, `-P PASS` — вхід
- `-i ID` — ім'я клієнта
- `-t TOPIC` — топік
- `-m MSG` — повідомлення; `-s` — зі stdin, `-n` — порожнє
- `-q QOS` — 0, 1 або 2
- `-r` — брокер зберігає повідомлення для нових підписників

Див. також: [mosquitto_sub](mosquitto_sub.md).
