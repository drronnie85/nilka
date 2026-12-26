# mosquitto_sub

Receive MQTT messages

```
mosquitto_sub [-h HOST] [-p PORT] [-u USER] [-P PASS] -t TOPIC... [-v] [-C N] [-W SEC] [-q QOS]
```

- `-h HOST`, `-p PORT` — broker; `localhost`, 1883 by default
- `-u USER`, `-P PASS` — login
- `-i ID` — client id
- `-t TOPIC` — topic; several `-t` and the masks `+`, `#` are fine
- `-v` — print the topic too
- `-C N` — quit after N messages
- `-W SEC` — quit after this many seconds
- `-q QOS` — 0, 1 or 2

See also: [mosquitto_pub](mosquitto_pub.md).
