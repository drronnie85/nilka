# Мережа

[Зміст](README.md)

```lua
local r = http.execute{url = "https://wttr.in/Kyiv?format=3"}
if r.code == 200 then print(r.response) else print("помилка", r.code, r.error) end
```

Спершу має бути WiFi: `wifi.state() == "connected"`. `http.execute` зупиняє програму, поки не прийде відповідь, — у грі чи віджеті беріть `http.request`,
він працює у фоні.

| Модуль | Для чого |
|---|---|
| [`http`](#http) | завантажити сторінку, файл, викликати API |
| [`mqtt`](#mqtt) | розумний дім |
| [`net`](#net--tcp-сокети), [`httpserver`](#httpserver) | власний протокол / відповідати браузеру |
| [`crypto`](#crypto) | хеші, шифрування |

## http

- `http.execute{url, method = "GET", body, headers, file} -> {code, size, response, error}` — синхронно;
  `file` — зберегти тіло у файл (папки створюються); `headers` — `{Authorization = "Bearer ...", ["Content-Type"] = "application/json"}`, з ними
  перенаправлення не виконуються: повернеться сам код 301/302.
- `http.request{...} -> job` — у фоні: `job:done()`, `job:result()` (таблиця як у `execute` або `nil`),
  `job:cancel()`. Запити йдуть по черзі, з'єднання з хостом тримається відкритим.

- `http.download{url =, image = | file =, names =, title =} -> true | nil, err` — довантажити файли, яких ще немає. `names` — список, кожна назва
  стає на місце `%s` в `url` і в шляху; `image` — картинка для [`display.image_file`](graphics.md#image--спрайти) (формат файлу — справа системи),
  `file` — файл як є. Новий виклик замінює список попереднього. Не можна зараз — `nil` і чому: `"no WiFi"`, `"permission denied: net"`,
  `"busy"` (користувач саме щось робить) або помилка, з якою ця адреса не далася менш ніж 30 с тому. Просто кличте знову, доки чогось бракує.
- `http.downloading() -> n [, err]` — скільки файлів ще в дорозі й остання помилка.

Програма для всіх плат та сама, а завантаження — ні: зазвичай воно йде у фоні, а де на HTTPS поруч із полотном бракує пам'яті (Cardputer),
система на цей час закриває програму, показує `title` і «1 / 6» й відкриває її знову (Esc — не відкривати). Тому те, що має пережити
завантаження, тримайте в `state`.

HTTPS перевіряється вбудованим набором кореневих сертифікатів.

## net — TCP-сокети

- `net.connect(host, port [, timeout_ms]) -> fd | nil, err`
- `net.listen(port [, backlog]) -> fd`, `net.accept(server [, timeout_ms]) -> fd, client_ip | nil, "timeout"`
  (без тайм-ауту — чекає, поки не прийде клієнт або скрипт не перервуть)
- `net.send(fd, data) -> n | nil, err`
- `net.receive(fd [, max = 1024 [, timeout_ms]]) -> data | nil, "timeout" | "connection closed"`
- `net.settimeout(fd, ms)` (за замовчуванням 5000), `net.close(fd)`.
- `net.resolve(host) -> ip | nil`, `net.ping(ip [, timeout_ms = 1000]) -> rtt_ms, ttl | nil` (ICMP echo).
- `net.trace(ip, ttl [, timeout_ms]) -> addr, rtt_ms, reached | nil` — хто відповів на ICMP echo з таким TTL (traceroute).
- `net.connections() -> {{local_ip, local_port, remote_ip, remote_port, state}, ...}` — TCP-з'єднання й порти, що слухають.
Сокети, не закриті скриптом, закриваються, коли він завершується.

## httpserver

```lua
local srv = httpserver.listen(8080)
while true do
  local req = httpserver.accept(srv, 1000)   -- {fd, client_ip, method, path, query, headers, body}
  if req then
    httpserver.respond(req.fd, 200, {["Content-Type"] = "text/plain"}, "hello " .. req.path)
  end
end
```
Заголовки запиту — ключі малими літерами. `respond` закриває з'єднання.

## mqtt

MQTT 3.1.1 поверх TCP (без TLS).
- `mqtt.connect{host, port = 1883, client_id, username, password, keepalive = 60} -> client | nil, err`
- `mqtt.subscribe(c, topic [, qos])`, `mqtt.unsubscribe(c, topic)`,
  `mqtt.publish(c, topic, payload [, qos [, retain]])`
- `mqtt.receive(c) -> {topic, payload} | nil` — не блокує; викликати часто (тут же ping keepalive)
- `mqtt.connected(c)`, `mqtt.disconnect(c)`.

## crypto

- `crypto.encrypt(text, key) -> hex`, `crypto.decrypt(hex, key) -> text | nil, err` — AES-CBC, PKCS7,
  випадковий IV на початку (сумісно з Keira); ключ — 16/24/32 байти.
- `crypto.aes_ctr(data, key, iv) -> string` — AES-CTR: той самий виклик шифрує й розшифровує; `iv` — 16 байтів (початковий лічильник).
- `crypto.x25519(priv) -> pub`, `crypto.x25519(priv, peer) -> secret | nil, err` — обмін ключами X25519; усе — по 32 байти
  (`priv` — `crypto.random(32)`), секрет перед ужитком варто пропустити через `sha256`.
- `crypto.md5(s)`, `crypto.sha256(s)` -> hex; `crypto.crc32(s)` -> число.
- `crypto.hash("sha256" | "md5" | "crc32") -> h` — частинами (великий файл): `h:update(s)` (можна ланцюжком), `h:hex()`.
  Готове для файлу — `require("hashsum").file(path, "sha256") -> hex, розмір | nil, помилка`.
- `crypto.base64_encode(s)`, `crypto.base64_decode(s)`; `crypto.random(n)` — n випадкових байтів.
