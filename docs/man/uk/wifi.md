# wifi

Мережі WiFi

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

- `status` — стан (типово)
- `on`, `off` — увімкнути, вимкнути
- `scan` — які мережі поруч
- `connect` — підключитись; пароль запам'ятовується
- `disconnect`, `forget` — від'єднатись / забути мережу
- `txpower` — потужність передавача, 2–19,5 дБм
- `setup` — своя мережа, щоб налаштувати пристрій з телефона; `password` — її пароль. Поки вона працює, веб-сервер мовчить
- `fallback` — піднімати її самій, коли немає жодної знайомої мережі; типово — лише на платах без екрана

Див. також: [ip](ip.md), [iwlist](iwlist.md), [hostname](hostname.md).
