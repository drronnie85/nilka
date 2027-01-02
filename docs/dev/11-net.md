# Мережа й сервіси: WiFi, HTTP, UART, SSH, Web, портал

> Витяг з `CLAUDE.md` -> «Архітектура». Карта всіх тем — [README](README.md). Перехресні
> посилання «вище/нижче» можуть вести в інший файл теми.

- `nilka::wifi` (`wifi_sta.h` — НЕ `wifi.h`: на Windows `<WiFi.h>` підхоплював би наш файл) — радіо, асинхронний скан,
  connect, State/Error. ESP: `wifi_esp.cpp` (Arduino WiFi, autoReconnect вимкнено, persistent(false)); sim: `sim/sim_wifi.cpp`
  (вигадані мережі; "nilka-home" пароль "password", "Coffee Free" відкрита, інші — Wrong password).
- `src/services/network` — сервіс: пам'ятає enabled і паролі (prefs "wifi": `p<FNV-хеш SSID>`, `last`), зберігає пароль
  після успішного підключення, автопідключення до last з backoff 5..60 с; `holdAutoConnect()` — поки відкриті налаштування.
- Точка налаштування WiFi (`src/services/portal`, 12.2026): AP+STA (`wifi::startAp`, WPA2, ім'я = hostname, пароль prefs "wifi"/"appass",
  типовий `nilka-setup`), DNS на все -> наша адреса (`net::listenUdp`), DHCP option 114, сторінка на 80 (web тим часом не слухає;
  спільний HTTP — `services/web/httputil.*`). Зміна мережі — з паролем root (checkRemote). Коли піднімати — `network::fallbackTick`:
  "wifi"/"fallback" (типово лише без `NILKA_HAS_DISPLAY`; там і "enabled" типово 1): немає збереженої — 3 с, не підключається — 60 с;
  прибирає після підключення (30 с, якщо сторінкою користувались). Поки сторінка зайнята (`portal::busy`), автопідключення
  стоїть — воно перекидало б канал точки. Таск 8 КБ PSRAM. Sim: AP — прапорець, сторінка 127.0.0.1:80/8080. На залізі НЕ перевірено.
- `nilka::timesync` — POSIX TZ у prefs "clock"/"tz" (за замовч. Київ), SNTP (configTzTime) після підключення; до синхронізації
  часу нема (годинник сховано). sim — час ПК. `nilka::battery` — `NILKA_BATTERY_PIN/MUL/DIV` (`computer()` — ПК на USB або usbdrive -> у віджеті значок USB замість батарейки; Лілка: GPIO3, 33k/100k; Knob: GPIO1 = BATT_ADC,
  10k/10k від лінії 5V — понад 4.4 В `external()` = USB; інакше — `HWCDC::isPlugged()` (SOF від ПК; зарядку без даних Лілка не бачить)), 3.2..4.1 В, -1 — немає. `sys::freeHeap()` — внутрішня RAM.
- `nilka::net` (`net.h`) — неблокуючі TCP-сокети: ESP lwIP, sim winsock (лише 127.0.0.1, лінкується ws2_32).
- `src/services/telnet` — сервер на 23, типово ВИМКНЕНИЙ (prefs "telnet"/enabled; для тестів sim telnet-ом — `telnet/enabled` = 1 у nilka_prefs.txt). IAC WILL ECHO/SGA,
  посимвольний режим, ехо сервером, вхід login:/Password: користувачем ОС (3 спроби), idle 15 хв. Слухає при WiFi Connected (у sim — завжди).
- `src/services/ssh` — SSH-2 сервер (порт 22, sim — ще й 2222, за замовч. увімкнений, prefs "ssh"/enabled; ключі хоста там само:
  ed25519 = seed, ecdsa = priv||pub, hex — читає лише root: secretPref, rom/bin/prefs.lua). `transport.*` — пакети, KEX (curve25519,
  nistp256, strict kex), шифри (aes-gcm, aes-ctr + hmac-sha2-256[-etm]), rekey лише за запитом клієнта; `ssh.cpp` — вхід (пароль
  `users::checkRemote` / ключ з ~/.ssh/authorized_keys, рядки з опціями не діють), один канал: shell з pty -> Terminal, exec -> таск
  "cmd" (24 КБ PSRAM, uid користувача) через `Pipe` (pipe.h); `scp.cpp` — старий `scp -O`; `sftp.cpp` — SFTP v3
  (subsystem, той самий таск/uid/Pipe; до 6 відкритих файлів на сеанс, простій сеансу рахується). RSA для входу на сервер свідомо немає (лише в sim — ним перевіряється клієнт).
  `ssh-copy-id` працює (для нього — sh -c, exec, umask/chmod-заглушки, tail -c). Зворотний тиск: команда чекає в
  `Pipe::throttle` (16 КБ), Terminal — через `Output::throttle()` лише в таску "cmd" (inJob), поза м'ютексом TermOut. Крипто — `pkcrypto.h`:
  ESP PSA/esp_aes (crypto_esp.cpp), sim CNG, Ed25519/X25519 — свій `ed25519.cpp` (PSA Ed25519 не вміє). Вхід ~1.2 с, ~110 КБ/с.
  Клієнт (12.2026): `Transport` без HostKeys — бік клієнта; `client.cpp` — known_hosts, вхід (ключ, keyboard-interactive, пароль), сеанс у таску
  самої команди (без Lua й свого таску: Cardputer), вікно 64 КБ (без PSRAM 8), keepalive 30 с / обрив 90 с. Команди — `shell/cmd_ssh.cpp`
  (ssh, scp, sftp, ssh-keygen, ssh-copy-id), застосунок — `rom/apps/ssh` (пише `~/.ssh/config`, термінал — `ui.open("terminal", "ssh ...")`).
  Транспорти оболонки самі роблять \n -> \r\n, тому самотній \n від повноекранних програм клієнт міняє на ESC D. Застосункам з обмеженнями — заборонено.
  Ключі користувача — ще й RSA (rsa-sha2-256, `rsa.cpp`: DER для PSA) і з паролем (`bcrypt_pbkdf.cpp`, пароль питаємо, лише коли сервер ключ
  прийме; 24 раунди на Cardputer — 7 с). scp/sftp — `sftpclient.cpp` поверх `Link` (підсистема sftp як потік байтів): 4 запити по 15 КБ у дорозі (без PSRAM 2 по 3).
  Немає: пробросу портів. Тест — 44_ssh_client (проти свого сервера).
  Перевірка: OpenSSH-клієнт (усі шифри/KEX, scp -r з порівнянням, RekeyLimit, зіпсовані пакети) у sim і на залізі (12.2026).
- `nilka::sys::reboot()`. `os::reallocLarge` (PSRAM), `os::startTask` — fn може повернутись (таск видаляється сам).
- `nilka::uart` (`uart.h`) — порт для застосунків: ESP UART2 (UART1 — міст BT), піни за замовч. `NILKA_EXT_UART_RX/TX`
  (Лілка: P4=47 / P3=48, як у Keira); sim — вигаданий GPS ($GPGGA щосекунди біля Києва). `nilka::http` (`http.h`) — синхронний
  HTTP(S): ESP esp_http_client + esp_crt_bundle (редиректи вручну), sim WinHTTP; file — у файл (папки створює, невдалий видаляє).
  Lua (`lua/comm.cpp`): serial.* (`serial.supported` — є UART плати; Knob — ні), http.execute і http.request (у фоні: job:done/result/cancel;
  таск "http" 10 КБ, стек у PSRAM (файли — через проксі fs), черга по одному, живе поки є робота +15 с; keep-alive — одне збережене з'єднання на scheme://host;
  GET/HEAD — до 2 повторів, на старому з'єднанні відповіді чекає 3 с, далі 5 с (слабкий WiFi Knob); `http::closeIdle` наприкінці скрипта){url, method, body, headers, file} як у Keira, headers — наше: з ними редиректів немає, щоб токен не пішов на чужий хост; console.print -> sys.log.
  Сумісність з Keira: абсолютні шляхи поза /flash і /sd — від кореня SD ("/gps" -> "/sd/gps"); `state` = nil, якщо файлу стану
  немає (скрипти пишуть `state = state or {...}`); шрифт print за замовч. 20 (10x20). GPS-трекер користувача (автор — він сам) —
  пакет tracker (-> /usr/apps/tracker; маніфест, @config tiles; приймач — пакет `gps`), state і кеш тайлів OSM — ~/appdata/usr/apps/tracker
  (TILES_DIR = fs.cache_dir()/tiles у modules/tracker.lua; без fs.cache_dir — як у Keira). require — імена файлів у нижньому регістрі (LittleFS).
  package.path: папка скрипта (runFile), /rom/lua, /usr/lib, ~/lib, cwd (системні — раніше за ті, куди пише не-root).
- Сервіси — `system/svc.*` (замість колишнього services/autorun): одна таблиця вбудованих (wifi telnet ftp web cron syslogd —
  enabled/setEnabled/status) і Lua-сервісів (`/etc/services.d/NAME`: exec, enabled, restart no|on-failure|always, desc).
  Lua-сервіс — таск "svc" 24 КБ PSRAM, перезапуски в тому самому таску (пауза 5..60 с); `Context::service/stopRequested/setStatus`;
  м'яка зупинка: stopRequested -> service.stopping(), luart::sleep прокидається, цикл прелюдії виходить, service.on_stop();
  сторож "svc stop" через 5 с ставить kill (aborted). Лог — "[NAME] ...".
  Shell `service` (Lua `rom/bin/service.lua`): list, NAME status|start|stop|restart|enable|disable [--now]|log|restart-policy, add, remove, reload
  (enable/disable — як systemctl: лише автозапуск, `--now` — ще й старт/стоп; Lua `service.enable(name, now)`; у GUI «Автозапуск», «Рестарт»).
  Пояси — `nilka::timesync::zones()` (спільні для Settings і `timedatectl`, Lua time.zone/set_zone/zones); `wifi txpower`.
  Lua `service.*` — openService у modules.cpp. UI: `rom/apps/services` (Параметри -> Застосунки -> Сервіси, без wifi/ssh/telnet/ftp/web — вони в Зв'язку; сторінка сервісу).
  Демо — `examples/lua/heartbeat.lua`.
- mDNS (`nilka::mdns`, `mdns_svc.h`: ESPmDNS / sim — лог): network при Connected -> `network::announce()` (ім'я + _telnet/_ftp/_http
  для увімкнених; сервіси викликають announce у setEnabled), при втраті — end. Ім'я — prefs "wifi"/"host" ("" — `nilka-xxyyzz` з MAC,
  щоб кілька пристроїв не конфліктували), `wifi::setHostname` до увімкнення радіо. Потужність — prefs "wifi"/"txpower" (чверті дБм, 0 — ядро),
  Settings -> Мережа (WiFi; Сервери: Telnet, FTP, Web); у WiFi — Power (до 19.5 дБм, більше S3 не дає); ім'я — Система -> Ім'я.
- `services/web` — HTTP 80 (sim: 80, зайнятий — 8080), prefs "web"/enabled, Basic — користувач ОС (OTA — лише root, інакше 403), один клієнт; `/` сторінка (XHR upload), `/info` JSON,
  `/screenshot.png`, POST `/update` (тіло = firmware.bin, потрібен Content-Length) -> `nilka::ota` (Arduino Update; sim пише nilka_ota.bin) -> reboot.
  Таск 8 КБ внутр. (пише flash). UI — `rom/share/settings/Apps/Servers`.
- WiFi вимикається лише через `network::radio(false)` (27.12.2026): mDNS треба закрити ДО знищення netif, інакше panic (було на всіх платах).
  `network::suspend(bool)` — вимкнути радіо на час гри (`NILKA_LITE`), не чіпаючи збереженого `enabled`.
- TLS без PSRAM — `tls_lite.cpp`: `--wrap` mbedtls_ssl_setup / free / write і net_recv дає вихідний буфер 2 КБ і приймальний 6 КБ замість 16
  (повний — коли є місце, `tls::roomy`). З малим буфером http_esp.cpp качає GET частинами по 4 КБ (Range, If-Range): запис сервера мусить у нього
  вміститись, більший — `overflow` і чесна помилка.
