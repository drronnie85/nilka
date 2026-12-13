# Lua API nilka

Lua 5.4. Скрипт запускається з файлового менеджера (тап на `.lua`), з консолі (`lua FILE [ARG...]`) або
з REPL (`lua`). Скрипти шукаються в папці скрипта, `/flash/lua`, `/sd/lua` (`require`).
Шляхи — «пристроєві»: `/flash/...`, `/sd/...`; відносні — від папки скрипта.

Скрипт виконується НЕ в потоці інтерфейсу: можна крутити власний цикл. Home (свайп знизу догори / C) закриває полотно, як Back;
Settings (свайп справа наліво / D) відкриває налаштування поверх (з `capture_back` — обидва йдуть у гру). Back (свайп від верху на Knob,
B на Лілці) закриває полотно і зупиняє скрипт.

**Сервіси** — фонові скрипти (див. розділ [service](#service--фонові-сервіси)); колишній автозапуск `/home/autorun`
переноситься в сервіси сам.

**Шпалери-скрипт** — Settings -> Екран -> Шпалери -> Тип «скрипт» -> Файл: `display.*` малює під усіма звичайними
екранами (розмір — область вмісту, без статусбару), вводу немає; поки шпалер не видно (гра на весь екран) —
`display.render()` чекає. Зручно з `nilka.update/draw` і невеликим `nilka.fps`.

## Структура гри

```lua
nilka.fps = 30              -- частота кадрів (за замовчуванням 30)
nilka.fullscreen = true     -- до першого display.*: без статусбару
nilka.capture_back = true   -- Back іде у гру (controller.get_state().back), вихід — os.exit()

function nilka.init() end         -- один раз
function nilka.update(dt) end     -- dt — секунди від попереднього кадру
function nilka.draw() end         -- після draw — display.render() автоматично
```

Якщо `nilka.update`/`nilka.draw` визначені, після основного коду ОС сама крутить цикл кадрів.

### Збереження стану
`state` — таблиця з файлу стану (`return {...}`), або `nil`, якщо файлу немає
(пишіть `state = state or {...}`). Зберігається автоматично при виході, навіть після помилки.
Файл — `state` у папці застосунку (див. нижче). Поки його немає, читається старий `<скрипт>.state` поруч зі скриптом.
`state.save([path])`, `state.load([path]) -> bool`, `state.reset()`.

### Папка застосунку (appdata)
Усе, що застосунок зберігає, лежить у `/home/appdata/<шлях скрипта без розширення>` (переживає перезапис flash):

```
/flash/lua/bounce.lua            -> /home/appdata/flash/lua/bounce/
/sd/lua/asteroids/asteroids.lua  -> /home/appdata/sd/lua/asteroids/      (застосунок-папка: ім'я = папка)
    state     — таблиця state
    config    — значення @config
    data/     — власні файли застосунку: fs.data_dir()
```

`fs.data_dir([script]) -> path` — папка `data/` (створюється); без аргументу — для поточного скрипта,
з аргументом — іншого (`fs.data_dir("/flash/lua/tracker/tracker.lua")`). `fs.app_dir([script])` — сама папка застосунку.
Без картки (`/home` недоступна) — `/flash/appdata/...`. Старі `/home/state/**` переносяться сюди при старті.

```lua
local f = io.open(fs.data_dir() .. "/scores.txt", "a")
f:write(os.date() .. " " .. score .. "\n"); f:close()
```

### Маніфест і налаштування
Коментарі на початку скрипта (суцільний блок до першого рядка коду) описують застосунок:

```lua
-- @name    Клімат
-- @desc    Кондиціонери Home Assistant через MQTT
-- @author  nilka
-- @version 1.1
-- @icon    icon.png
-- @config  host text     "Брокер" maxlen=64 help="Адреса MQTT-брокера"
-- @config  port number   "Порт"   default=1883 min=1 max=65535
-- @config  pass password "Пароль"
```

- `@icon` — картинка PNG/BMP/JPEG (шлях відносно скрипта або абсолютний; зменшується під рядок меню) або назва
  символу: `home`, `settings`, `bell`, `wifi`, `gps`, `audio`, `video`, `image`, `play`, `tint`, `envelope`,
  `bluetooth`, `charge`, `game`... Без `@icon` — ▶. Назва й іконка — на робочому столі (у Files — ім'я файлу).
- `@config KEY TYPE "Назва" [default=...] [help="..."]` — поле налаштувань. Типи: `text` (`maxlen=`), `password`,
  `bool` (`default=true`), `select` (`options=a,b,c`), `number` (`min= max= step= unit=`), `color` (`default=#2E9BFF`).
- Довгий тап по скрипту (Files — деталі, робочий стіл) — назва, автор, версія, опис, «Налаштування» і
  «Скинути стан» (якщо є збережений `state`; з підтвердженням — видаляє файл стану).
  Там кожне поле редагується (енкодер / ←→ для чисел), довгий тап на полі — `help`; «Скинути до типових».
- У скрипті — глобальна таблиця `config` (`config.port` — число, `bool` — true/false, `color` — 0xRRGGBB,
  решта — рядки). Значення зберігаються в файлі `config` папки застосунку (рядки `key=value`), поруч зі `state`.
- `ui.config() -> changed` — відкрити ці налаштування зі скрипта; після закриття `config` перечитано.

## service — фонові сервіси

Будь-який скрипт можна запустити як сервіс: він працює у фоні у своєму таску, переживає закриття застосунків,
стартує при ввімкненні (якщо `enabled`) і перезапускається за політикою. `print` і помилки — у системний лог
з префіксом `[ім'я]` (`service NAME log`, `dmesg`). Сервіс може відкрити полотно, як звичайний скрипт.

Додати: `service add /flash/lua/heartbeat.lua` в оболонці, Settings -> Сервіси -> Додати, або `service.add(path)`.
Опис — файл `/etc/services.d/NAME` (можна писати руками, потім `service reload`):
```
exec=/flash/lua/heartbeat.lua
enabled=yes             # запускати при старті
restart=on-failure      # no | on-failure | always — пауза 5..60 с (подвоюється)
desc=Мій сервіс         # необов'язково; інакше @desc / @name маніфесту
```

Скрипт сервісу — звичайний: власний цикл або `nilka.init/update` (з `service.interval` — секунди між update
замість `nilka.fps`). Зупинка м'яка: `service.stopping()` стає `true`, `sys.sleep` прокидається, цикл `nilka.update`
завершується, викликається `service.on_stop()`; не завершився за 5 с — перерваний. `state` зберігається в обох випадках.

```lua
service.interval = 1
function nilka.update(dt)
    service.set_status("працюю " .. sys.millis() // 1000 .. " с")
end
function service.on_stop() print("бувай") end
-- або власний цикл:  while not service.stopping() do ... sys.sleep(1000) end
```

| | |
|---|---|
| `service.name` | ім'я цього сервісу (не сервіс — ім'я файлу) |
| `service.interval` | секунди між `nilka.update` (як у Keira) |
| `service.stopping() -> bool` | сервіс просять зупинитись |
| `service.on_stop` | функція, що викликається при м'якій зупинці |
| `service.set_status(text)` | рядок стану (видно в `service`, Settings -> Сервіси) |
| `service.list() -> {name...}` | працюючі Lua-сервіси (як у Keira) |
| `service.all() -> {{...}}` | усі сервіси: `name desc status state builtin enabled running` (+ Lua: `script restart restarts uptime`) |
| `service.info(name) -> {...} \| nil` | один сервіс |
| `service.start/stop/restart(name)` | `true` або `nil, помилка`; працює і з вбудованими (`wifi`, `telnet`, `ftp`, `web`, `cron`) |
| `service.enable/disable(name)` | Lua — автозапуск + запустити/зупинити; вбудовані — увімк./вимк. |
| `service.add(script [, name]) -> name` | новий сервіс (увімкнений і запущений) |
| `service.remove(name)` | зупинити й видалити опис |

Приклад — `data/lua/heartbeat.lua` (лог у `fs.data_dir()`, статус, `on_stop`).

## display — полотно

| Функція | Опис |
|---|---|
| `display.width`, `display.height`, `display.round` | розмір і форма (поля) |
| `display.rgb(r, g, b) -> color` | колір `0xRRGGBB` (можна писати й `0xFF8800`) |
| `display.clear([color])` | залити (чорним) |
| `display.pixel(x, y, color)` | |
| `display.line(x1, y1, x2, y2, color [, width])` | |
| `display.rect(x, y, w, h, color [, radius [, opa]])` | рамка; `opa` 0..255 |
| `display.fill_rect(x, y, w, h, color [, radius [, opa]])` | напівпрозорі скруглені підкладки |
| `display.circle(x, y, r, color)`, `display.fill_circle(...)` | |
| `display.arc(x, y, r, start, end, color [, width [, opa [, rounded]]])` | градуси, 0° — праворуч, за годинниковою; `r` — зовнішній радіус; кути 0..360 |
| `display.text(str, x, y, color [, size [, align]])` | `size` 14/20/28/48; `align` `"left"`/`"center"`/`"right"` відносно `x`; `y` — верх тексту |
| `display.text_size(str [, size]) -> w, h` | |
| `display.text_arc(str, cx, cy, r, angle, color [, size])` | текст по дузі: середина на куті `angle` (-90 — угорі, 90 — унизу), літери по дотичній, читається зліва направо; `r` — радіус середини рядка |
| `display.image(img, x, y [, t])` | спрайт (лівий верхній кут); `t` — `transforms` (поворот/масштаб/дзеркало навколо `(x, y)`) |
| `display.render()` | показати кадр |

Координати — цілі або дробові (відкидається дробова частина). Передається лише змінена область кадру.

### image — спрайти
- `image.load(path [, transparent]) -> img` — BMP (8/16/24/32), PNG, JPEG baseline; альфа < 128 — прозоро;
  `transparent` — колір, який не малюється.
- `image.rotate(img, degrees [, blank]) -> img` — новий того ж розміру, поворот за годинниковою.
- `img.width`, `img.height`, `img:free()`.

## controller — ввід

`controller.get_state() -> s` — стан з попереднього виклику (опитувати раз на кадр):

- `s.up/down/left/right/a/b/c/d/select/start` = `{pressed, just_pressed, just_released}` (Лілка);
- `s.rotate` — кроки енкодера (+ за годинниковою);
- `s.touch` = `{pressed, just_pressed, just_released, x, y}`;
- `s.gesture` — `"tap"`, `"long_press"`, `"swipe_up"`…, `"from_top"`…, `"to_left"`…, повні від краю до краю `"top_to_bottom"`, `"bottom_to_top"`, `"left_to_right"`, `"right_to_left"` або `nil`;
- `s.swipe` — `"up"`/`"down"`/`"left"`/`"right"` або `nil`;
- `s.next`, `s.prev` — кроки «далі/назад» (енкодер або стрілки), `s.activate`, `s.back`, `s.menu`, `s.home`, `s.settings` — bool (home/settings — лише з `capture_back`).
  Семантика однакова на Knob і Лілці.

`controller.caps() -> {keys, encoder, touch, round}`.

## sys

`sys.millis()`, `sys.sleep(ms)`, `sys.version()`, `sys.board()`, `sys.log(...)` (у Serial),
`sys.info() -> {chip, cores, mhz, flash, psram, heap_free, heap_total, psram_free, mac}`,
`sys.caps() -> {keys, encoder, touch, round, audio, buzzer, vibro}`, `sys.reboot()`,
`sys.screenshot([path]) -> path | nil, err` — PNG екрана (за замовчуванням `/home/screenshots/ДАТА_ЧАС.png`).

Змінні середовища: `os.getenv(name) -> string | nil`, `sys.env() -> {NAME = value, ...}` (копія). Скрипт, запущений
з оболонки (`lua x.lua`, `x.lua`, telnet / COM), бачить її змінні (`export`); інакше — типові `HOME PATH USER SHELL TMPDIR`.
`PWD` — поточна папка.

## fs

`fs.list(dir) -> {{name, dir, size}, ...}`, `fs.exists(p)`, `fs.isdir(p)`, `fs.size(p)`, `fs.mkdir(p)`,
`fs.remove(p)`, `fs.rename(a, b)`, `fs.path(p)` (абсолютний), `fs.cwd()`, `fs.data_dir([script])`, `fs.app_dir([script])`
(див. «Папка застосунку»).

Тимчасові файли (`/tmp` очищується при кожному старті; як `System.IO.Path` у .NET):

| | |
|---|---|
| `fs.temp_path()` | `"/tmp"` |
| `fs.temp_file([ext])` | створює порожній файл з унікальним іменем, повертає шлях (`/tmp/tmpk3x9a0qz.tmp`; `ext` за замовч. `.tmp`) |
| `fs.temp_dir()` | створює нову порожню папку, повертає шлях |
| `fs.random_name([ext])` | лише випадкове ім'я (`k3x9a0qz.ext`), нічого не створює |
| `os.tmpname()` | унікальне ім'я в `/tmp`, файл не створюється |

Стандартні `io.open`, `io.lines`, `dofile`, `loadfile`, `os.remove`, `os.rename` розуміють шляхи пристрою.

## wifi

`wifi.state()` — `"off"`/`"disconnected"`/`"connecting"`/`"connected"`; `wifi.ip()`, `wifi.ssid()`, `wifi.rssi()`.

## Консольні програми: io.read і term

Скрипт, запущений з консолі (telnet або USB-COM: `lua FILE`, `FILE.lua`, команда з `PATH`), читає клавіатуру
термінала — можна писати інтерактивні текстові програми й ігри (приклад — `data/lua/termdemo.lua`).

- `io.read([fmt...])` — `"l"` рядок (за замовчуванням), `"L"` з `\n`, `"n"` число, `"a"` усе до ^D, число —
  стільки символів. Відлуння й Backspace робить nilka; ^D на порожньому рядку — `nil` (кінець вводу), ^C — переривання.
  `io.lines()` без файлу — рядки з термінала. Без термінала (запуск з Files) `io.read` відкриває діалог вводу.
  У конвеєрі (`cat data.txt | lua filter.lua`) `io.read`/`io.lines()` читають stdin без відлуння, `print` — у наступну
  стадію. Кожен запущений скрипт видно в `ps`; `kill PID` перериває його (як ^C).
- `term.available` — є термінал (інакше `getkey` — помилка).
- `term.getkey([timeout_ms]) -> key | nil` — одна клавіша без Enter; `nil` — час вийшов (`0` — лише перевірити).
  Клавіші: символ (`"a"`, `"я"`, `" "`), `"enter"`, `"backspace"`, `"tab"`, `"esc"`, `"up"`, `"down"`, `"left"`,
  `"right"`, `"home"`, `"end"`, `"pgup"`, `"pgdn"`, `"insert"`, `"delete"`, `"f1"`..`"f12"`, `"ctrl+a"`..., `"alt+x"`.
- `term.readline([prompt]) -> text | nil` — як `io.read()`, з підказкою.
- `term.write(...)` — без переведення рядка (як `io.write`).
- `term.clear()`, `term.clear_line()`, `term.move(col, row)` (з 1), `term.cursor(show)`, `term.alt_screen(on)` —
  окремий екран (як у `vim`/`top`: після виходу повертається попередній вміст).
- `term.color(fg [, bg])` — назва (`"red"`, `"bright_green"`, `"default"`...), `0..255` (палітра 256) або `0xRRGGBB`;
  `term.style("bold", "underline", "reverse", "dim", "italic", "blink", "reset")`, `term.reset()`.
- `term.size() -> cols, rows` — питає термінал (немає відповіді — 80, 24).

Наприкінці скрипта колір, курсор і alt-екран відновлюються самі.

## ui — системні діалоги

- `ui.alert(title, text)`;
- `ui.ask(title, text [, default_yes = true]) -> true | false | nil` — «Так / Ні»; `default_yes` — який пункт вибрано
  на старті (для небезпечних дій — `false`);
- `ui.menu(title, items [, fn]) -> index | nil`; з `fn` меню не закривається, `fn(i)` викликається на вибір
  (поверне `true` — закрити);
- `ui.input(title [, default [, masked]]) -> text | nil`;
- `ui.pick_file(title [, dir] [, exts]) -> path | nil` — вибір файлу (корінь — home/, sd/, flash/, etc/...); `dir` — поточний вибір: файл
  відкриває свою папку з ним підсвіченим, папка — відкривається, `nil` — корінь; `exts` —
  `{"png", "jpg"}` або `"png,jpg"`, без — усі файли; `ui.pick_folder(title [, dir]) -> path | nil` — вибір папки;
- `ui.pick_color(title [, rgb = 0x808080]) -> rgb | nil` — вибір кольору (відтінок / насиченість / яскравість), 0xRRGGBB;
- `ui.config() -> changed` — налаштування скрипта з `@config` (див. «Маніфест і налаштування»);
- `ui.notify(text [, ms])` — не блокує.

Діалоги блокують скрипт до відповіді; Back — `nil`.

## statusbar

`statusbar.add(text [, "left"|"center"|"right"]) -> w`; `w:set(text)`, `w:remove()`.
Віджет прибирається сам, коли скрипт завершився.

## audio, buzzer, vibro

Кожен модуль має `available`.

- `audio.load(path) -> sound | nil, err` — WAV, MP3, MOD, MIDI цілком (до 20 с);
  `sound.seconds/rate/channels`, `sound:play(opts)`, `sound:free()`.
- `audio.stream(path [, opts]) -> voice` — музика будь-якої довжини.
- `audio.play(sound [, opts]) -> voice`; `opts` — гучність 0..100 або `{volume, loop, speed}`.
- `audio.tone(freq, ms [, wave [, volume]]) -> voice`; `wave`: `"square"`, `"sine"`, `"triangle"`, `"saw"`,
  `"noise"`; `ms = 0` — доки не `stop`.
- `audio.freq(voice, hz)`, `audio.stop([voice])`, `audio.playing([voice])`, `audio.volume([v])`,
  `audio.pause(voice [, bool])`, `audio.position(voice)`, `audio.duration(voice)`.
- `buzzer.play(freq [, ms])`, `buzzer.play_melody({{freq, size}, ...}, tempo)`, `buzzer.stop()`,
  `buzzer.playing()`, `buzzer.hardware`; ноти `notes.C4`, `notes.AS5`, `notes.REST`…
- `vibro.play(effect)` — 1..123 (DRV2605) або `"click"`, `"sharp"`, `"bump"`, `"double"`, `"triple"`, `"tick"`,
  `"buzz"`, `"alert"`; `vibro.pulse(ms [, strength])`, `vibro.stop()`.

Наприкінці скрипта звук і вібро зупиняються.

## serial

`serial.supported` — чи є на платі UART (Knob — ні).
`serial.begin([baud [, config [, rx [, tx]]]])`, `serial.available()`, `serial.read([n])`, `serial.peek()`,
`serial.write(s | byte)`, `serial.print(...)`, `serial.println(...)`, `serial.flush()`, `serial.end()`.

## ext — піни розширення

GPIO, ШІМ, АЦП, I2C, UART — однаково, звідки б не були піни: модуль extbridge по ESP-NOW (Knob) чи роз'єм
розширення Лілки ([протокол](ext-protocol.md), Settings -> Розширення). Номер піна — GPIO пристрою (`ext.info().pins`).

| Функція | Опис |
|---|---|
| `ext.available` | є джерело пінів |
| `ext.ready()`, `ext.state()`, `ext.wait([сек])` | на зв'язку; `"off"`/`"searching"`/`"connected"`/`"pairing"`; дочекатися (5 с) |
| `ext.info()` | `{chip, firmware, mac, i2c, uart, pins = {{gpio, name, input, output, adc, pwm}}}` або nil |
| `ext.find(name)` | GPIO за підписом (`"LED"` на C3, `"P3"` на Лілці) |
| `ext.mode(pin, "in"\|"out"\|"pullup"\|"pulldown"\|"od" [, рівень])` | режим піна |
| `ext.write(pin, 0\|1\|bool [, at])`, `ext.read(pin)` | рівень; `at` — `ext.micros()`, коли перемкнути (точно, за годинником модуля) |
| `ext.pwm(pin, hz, duty)` | ШІМ, duty 0..1 (hz 0 — вимкнути) |
| `ext.adc(pin)` | мВ |
| `ext.watch(pin [, ms])`, `ext.stream(pin, ms)`, `ext.event()` | події зміни піна (антидребезг) / потік АЦП; `{type = "pin"\|"adc", pin, value, time}` або nil |
| `ext.i2c_begin(bus, sda, scl [, hz])`, `ext.i2c_scan(bus)`, `ext.i2c(bus, addr, wr, n)` | I2C: транзакція -> статус (0 — ок), прочитане |
| `ext.uart_begin(port, rx, tx, baud)`, `ext.uart_write`, `ext.uart_available`, `ext.uart_read(port [, n])` | UART |
| `ext.error()`, `ext.shutdown()` | остання помилка; усі піни — входи |

Помилка — `false`/`nil` і текст у `ext.error()`. Налаштування пінів живуть і після скрипта; після обриву зв'язку модуль
повторює їх сам. Приклад — `data/lua/c3led.lua` (світлодіод на C3: тап — увімк./вимк.).

## http

- `http.execute{url, method = "GET", body, file} -> {code, size, response, error}` — синхронно;
  `file` — зберегти тіло у файл (папки створюються).
- `http.request{...} -> job` — у фоні: `job:done()`, `job:result()` (таблиця як у `execute` або `nil`),
  `job:cancel()`. Запити йдуть по черзі, з'єднання з хостом тримається відкритим.

HTTPS перевіряється вбудованим набором кореневих сертифікатів.

## net — TCP-сокети

- `net.connect(host, port [, timeout_ms]) -> fd | nil, err`
- `net.listen(port [, backlog]) -> fd`, `net.accept(server [, timeout_ms]) -> fd, client_ip | nil, "timeout"`
  (без тайм-ауту — чекає, поки не прийде клієнт або скрипт не перервуть)
- `net.send(fd, data) -> n | nil, err`
- `net.receive(fd [, max = 1024 [, timeout_ms]]) -> data | nil, "timeout" | "connection closed"`
- `net.settimeout(fd, ms)` (за замовчуванням 5000), `net.close(fd)`.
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
- `crypto.md5(s)`, `crypto.sha256(s)` -> hex; `crypto.crc32(s)` -> число;
  `crypto.base64_encode(s)`, `crypto.base64_decode(s)`; `crypto.random(n)` — n випадкових байтів.

## transforms, geometry

- `transforms.new()` — одинична матриця 2x2; `t:scale(x [, y])`, `t:rotate(deg)` (за годинниковою),
  `t:multiply(o)`, `t:inverse()` — повертають нову; `t:vtransform(x, y) -> x, y`, `t:get()`, `t:set(m)`.
  Малювати: `display.image(img, x, y, t)` (Keira: `display.draw_image_transformed`).
- `geometry.intersect_lines(ax, ay, bx, by, cx, cy, dx, dy)` — чи перетинаються відрізки;
  `geometry.intersect_aabb(ax, ay, aw, ah, bx, by, bw, bh)`, `point_in_rect`, `point_in_circle`, `intersect_circles`.

## Сумісність з KeiraOS

Більшість скриптів для Keira (Лілка) запускаються без змін: `lilka` = `nilka`;
`display.color565/fill_screen/draw_*/print/set_cursor/...`, `resources.load_image/rotate_image/delete/
read_file/write_file/load_audio`, `util.time/sleep/exit/free_ram`, `math.clamp/lerp/map/dist/rotate/...`,
`console.print`, `audio.play/stop/set_volume/...`. Абсолютні шляхи поза `/flash` і `/sd` відраховуються від
кореня SD (`/gps` → `/sd/gps`).

Приклади — у `data/lua/` (`hello`, `bounce`, `input`, `sound`, `vibro`, `asteroids`).
