# mosquitto_pub

Publish an MQTT message

```
mosquitto_pub [-h HOST] [-p PORT] [-u USER] [-P PASS] -t TOPIC (-m MSG | -s | -n) [-q QOS] [-r]
```

- `-h HOST`, `-p PORT` — broker; `localhost`, 1883 by default
- `-u USER`, `-P PASS` — login
- `-i ID` — client id
- `-t TOPIC` — topic
- `-m MSG` — message; `-s` from stdin, `-n` empty
- `-q QOS` — 0, 1 or 2
- `-r` — the broker keeps the message for new subscribers

See also: [mosquitto_sub](mosquitto_sub.md).
