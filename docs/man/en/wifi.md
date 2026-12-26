# wifi

WiFi networks

```
wifi [status|on|off|scan]
wifi connect SSID [PASS]
wifi disconnect
wifi forget SSID
wifi txpower [DBM|default]
wifi setup [on|off]
wifi setup password [PASS]
wifi fallback on|off
```

- `status` — state (default)
- `on`, `off` — turn on, turn off
- `scan` — which networks are near
- `connect` — connect; the password is remembered
- `disconnect`, `forget` — disconnect / forget the network
- `txpower` — transmitter power, 2–19.5 dBm
- `setup` — the device's own network, to set it up from a phone; `password` is its password. While it works, the web server is silent
- `fallback` — start it by itself when no known network is around; by default only on boards without a screen

See also: [ip](ip.md), [iwlist](iwlist.md), [hostname](hostname.md).
