# Система

[Зміст](README.md)

Час, файли, WiFi, батарея, користувачі й відомості про пристрій.

```lua
local t = time.now()                       -- nil, поки годинник не виставлено
if t then print(string.format("%02d:%02d", t.hour, t.min)) end
print(battery.level() .. " %, " .. wifi.state())
for _i, f in ipairs(fs.list("/sd")) do print(f.name, f.dir and "папка" or f.size) end
```

Позначка «root» — функцію може викликати лише адміністратор; решті — помилка `permission denied`. Програмі з екрана на один виклик такі права дає
[`ui.require_admin`](ui.md).

## sys

| Функція | Опис |
|---|---|
| `sys.millis()`, `sys.sleep(ms)` | мілісекунди від старту / зачекати |
| `sys.log(...)` | рядок у журнал (`dmesg`) |
| `sys.syslog() -> text` | увесь журнал поточного запуску |
| `sys.version()`, `sys.board()` | версія nilka / назва плати |
| `sys.info() -> {...}` | `chip cores mhz flash psram heap_free heap_total psram_free mac os version compiler lvgl reset_reason width height round sd` |
| `sys.heap() -> {ram = {total, free, min, block}, psram = {...}}` | пам'ять: `min` — найменше вільне з початку роботи, `block` — найбільший суцільний блок |
| `sys.tasks() -> {{id, name, core, priority, stack, stack_free, psram, runtime}...}, total_runtime` | задачі FreeRTOS; завантаження — приріст `runtime` / приріст `total_runtime`. У симуляторі — порожньо |
| `sys.inputs()`, `sys.audio()` | рядком: `"touch, encoder"`, `"i2s, buzzer, vibro"` |
| `sys.screenshot([path]) -> path \| nil, err` | знімок екрана, типово `~/screenshots/ДАТА_ЧАС.png` |
| `sys.reboot()` | перезапустити (root) |
| `os.exec(cmd)` | закінчити скрипт і виконати `cmd` замість нього: пам'ять Lua тоді вже вільна. Лише для команд ОС (`/rom`, `lua --trust`) |
| `sys.manifest([path]) -> {...} \| nil` | маніфест скрипта, перекладений: `name title desc author version icon config requires runnable fields`; `config` — кількість полів, `fields` — самі поля (`key type label default help unit min max step maxlen options option_labels`) |
| `sys.app_config([script]) -> {key = "..."}`, `sys.set_app_config(script \| nil, key, value)` | налаштування скрипта рядками / записати одне |
| `sys.reload_config()` | перечитати `config`: сервіс так бачить зміни, зроблені в налаштуваннях, без перезапуску |

Змінні середовища: `os.getenv(name) -> string | nil`, `sys.env() -> {NAME = value, ...}` (копія). Скрипт, запущений
з оболонки (`lua x.lua`, `x.lua`, telnet / COM), бачить її змінні (`export`); інакше — типові `HOME PATH USER SHELL TMPDIR`.
`PWD` — поточна папка.

`os.exit([code])` — завершити скрипт; код іде в `$?` оболонки (`true`/без аргументу — 0, `false` — 1). Помилка Lua — `$?` = 1.

## Залізо

- `sys.has("screen" | "uart|ext") -> bool` — чи є залізо (`|` — будь-що з переліченого); `sys.capabilities() -> {...}` —
  що є: `screen round touch encoder keys audio mic buzzer vibro btaudio btkeyboard ble wifi sd psram uart` (= `serial`) `ext imu`.

## imu — датчик руху

Акселерометр і гіроскоп: нахил замість кнопок у грі, рівень, крокомір. Є в Cardputer Adv (`imu.available`). Дозволу не треба.

```lua
local m = assert(imu.open())
while true do
    local x, y = m:tilt()               -- градуси: праворуч і до себе — додатні
    print(math.floor(x), math.floor(y), m:steps())
    sys.sleep(100)
end
```

- `imu.open() -> m | nil, err` — увімкнути датчик (перший раз — близько 0,3 с); працює, поки хтось тримає його відкритим.
- `m:tilt() -> x, y` — нахил у градусах; `m:read() -> ax, ay, az, gx, gy, gz` — прискорення в g (лежить нерухомо — `az` близько 1) і оберти
  в градусах за секунду; `m:steps()` — кроків від `imu.open()`; `m:close()`.

## users — користувачі й групи

Хто що може — [Користувачі й права](../shell/users.md).

| | |
|---|---|
| `users.current() -> name`, `users.uid()`, `users.is_root()` | хто виконує скрипт |
| `users.list() -> {{name, uid, gid, home, shell}, ...}`, `users.find(name)` | користувачі |
| `users.groups() -> {{name, gid, members}, ...}`, `users.groups_of(name)` | групи |
| `users.can_sudo(name)`, `users.has_password(name)` | у групі sudo (або root) / пароль заданий |
| `users.set_password(name, new [, old]) -> true \| nil, err` | root — будь-кому; сам собі — зі старим паролем |
| `users.enabled(name)`, `users.set_enabled(name, bool) -> true \| nil, err` | може входити / увімкнути, вимкнути (root; не останнього і не того, хто на екрані) |
| `users.session() -> name \| nil`, `users.auto_login()`, `users.set_auto_login(name \| "")` | хто на екрані / автовхід ("" — вибір при старті; зміна — root) |
| `users.add(name)`, `users.remove(name)` | (root) новий — без пароля, вхід заблоковано до `set_password` |
| `users.add_to_group(user, group)`, `users.remove_from_group(user, group)` | (root) |

### Що програмі заборонено

Обмеження середовища (щоб скрипт не обійшов права): бібліотеки
`debug` немає; `load`/`loadfile`/`dofile`/`require` і сам скрипт (застосунок, сервіс, віджет, `lua -e`) — лише текст (байткод — помилка), C-модулів і `package.loadlib` немає;
`io.input`/`io.output` з іменем файлу — через ту саму перевірку, що й `io.open`; `ui.launch`/`ui.open` — лише застосунки,
запущені з екрана (`nilka.gui`), або root; `ui.open("text", path)` — лише файл, який скрипт може прочитати. Скрипт працює від імені того, хто його запустив (оболонка —
користувач сеансу; застосунок з екрана — `nilka`; сервіс — `user=`). Системні дії (`sys.reboot`, `prefs.set/remove/clear`,
`wifi.set_enabled/connect/...`, `service.start/stop/add/...`, `pkg.install/remove`, `ext.pair/...`, `users.add/...`) —
лише root, інакше помилка «permission denied (need root)»; запис у системні папки — `nil, "...: Permission denied"`.

## prefs — налаштування (NVS)

Рядки «простір/ключ» (простір і ключ — до 15 символів), ті самі, що бачить shell `prefs`.

| | |
|---|---|
| `prefs.get(ns, key [, default])` | рядок або `default` (nil); паролі WiFi (`wifi/p...`) — лише root |
| `prefs.set(ns, key, value)` | записати (число -> рядок), `true`/`false` |
| `prefs.remove(ns, key)`, `prefs.clear(ns)` | видалити ключ / увесь простір |
| `prefs.list([ns]) -> {{ns, key, value}, ...}` | без `ns` — усі простори, і системні ESP-IDF (`nvs.net80211`, `phy`) |
| `prefs.spaces() -> {"clock", "wifi", ...}` | імена просторів |

## fs

`fs.list(dir) -> {{name, dir, size}, ...}`, `fs.exists(p)`, `fs.is_dir(p)`, `fs.size(p)`, `fs.mkdir(p)`,
`fs.remove(p)`, `fs.remove_all(p)` (папка з усім вмістом), `fs.rename(a, b)`, `fs.path(p)` (абсолютний), `fs.cwd()`, `fs.data_dir([script])`, `fs.cache_dir([script])`, `fs.app_dir([script])`
(див. [Папка застосунку](app.md#папка-застосунку-appdata)), `fs.info(path) -> {total, used, free} | nil` — місце на томі (байти, числа з рухомою комою),
`fs.home()` — куди вказує `/home`, `fs.set_home(path) -> bool` — лише на /sd чи /flash (root).

Архів .zip — великий набір дрібних файлів одним файлом: список у пам'ять не вантажиться, розпаковується лише потрібне.

| | |
|---|---|
| `fs.zip_list(zip [, folder]) -> {{name, dir, size}, ...} \| nil, err` | що в теці архіву (без `folder` — у корені), як `fs.list` |
| `fs.unzip(zip, name, folder) -> n \| nil, err` | розпакувати в `folder` файл чи теку `name` (`""` — усе), шлях з архіву зберігається: `fs.unzip("/sd/a.zip", "x/b.txt", "/tmp")` → `/tmp/x/b.txt`; `n` — скільки файлів |

Тимчасові файли (`/tmp` очищується при кожному старті; як `System.IO.Path` у .NET):

| | |
|---|---|
| `fs.temp_path()` | `"/tmp"` |
| `fs.temp_file([ext])` | створює порожній файл з унікальним іменем, повертає шлях (`/tmp/tmpk3x9a0qz.tmp`; `ext` за замовч. `.tmp`) |
| `fs.temp_dir()` | створює нову порожню папку, повертає шлях |
| `fs.random_name([ext])` | лише випадкове ім'я (`k3x9a0qz.ext`), нічого не створює |
| `os.tmpname()` | унікальне ім'я в `/tmp`, файл не створюється |

Стандартні `io.open`, `io.lines`, `dofile`, `loadfile`, `os.remove`, `os.rename` розуміють шляхи пристрою; `io.open`/`io.lines`
читають і віртуальні `/proc/*`, `/dev/null`.

## wifi

`wifi.state()` — `"off"`/`"disconnected"`/`"connecting"`/`"connected"`; `wifi.ip()`, `wifi.ssid()`, `wifi.rssi()`, `wifi.mac()`,
`wifi.status() -> {state, enabled, ssid, rssi, ip, netmask, gateway, dns, bssid, channel}` (поля мережі — лише коли підключено).

Керування (через сервіс мережі — як Settings: стан і паролі запам'ятовуються):

- `wifi.enabled()`, `wifi.set_enabled(bool) -> true | nil, причина` (бракує пам'яті — увімкнеться після перезапуску);
- `wifi.scan() -> {{ssid, rssi, channel, security, secure, saved}...} | nil, err` — блокує до ~10 с;
  у фоні: `wifi.scan_start() -> true | nil, err`, далі `wifi.scan_result()` — список, `nil` (ще шукає) або `false` (помилка);
- `wifi.hold() -> h` — поки `h` живе (`h:release()` / кінець скрипта), автопідключення не заважає скануванню;
- `wifi.connect(ssid [, password [, wait = true]]) -> true | nil, причина` — чекає до 20 с (`wait = false` — лише почати;
  стан — `wifi.state()`, причина невдачі — `wifi.last_error()`); без пароля — збережений (або відкрита мережа);
  пароль запам'ятовується після успішного підключення; `wifi.saved(ssid) -> bool`;
- `wifi.disconnect()` (без автопідключення, доки не попросять), `wifi.forget(ssid)`;
- `wifi.hostname()`, `wifi.set_hostname(name) -> true | nil, err` (літери, цифри, `-`, до 32; `""` — за замовчуванням `nilka-xxyyzz`, `wifi.default_hostname()`);
- точка налаштування (своя мережа зі сторінкою вибору WiFi): `wifi.setup() -> {active, ssid, ip, fallback, password}`
  (`password` — лише root), `wifi.set_setup(bool)` — підняти / прибрати, `wifi.set_fallback(bool)` — піднімати самій без
  мережі (типово — лише плати без екрана), `wifi.set_setup_password(p) -> true | nil, err` (`""` — типовий); зміни — лише root;
- `wifi.txpower() -> дБм | nil` (типова), `wifi.set_txpower(дБм | nil)` — 2..19.5, nil/0 — типова (лише root);

## time

- `time.now() -> {hour, min, sec, day, month, year, wday} | nil` — місцевий час (`nil` — ще не синхронізований), `time.synced()`;
- `time.sync([server = "pool.ntp.org" [, timeout_s = 5]]) -> зсув у секундах | nil, err` — синхронізувати годинник зараз (root);
- `time.zone() -> TZ, назва | nil`, `time.zones() -> {{name, tz, id}, ...}` (`id` — IANA, `Europe/Kyiv`),
  `time.set_zone(назва | IANA | POSIX TZ) -> TZ | nil, err` (лише root; назва — без регістру, напр. "kyiv").

## battery

`battery.available`, `battery.level() -> 0..100 | -1` (батареї немає), `battery.usb()` — живлення від USB, `battery.computer()` — на USB комп'ютер (COM-порт) або режим USB-накопичувача, `battery.mv()`,
`battery.status() -> {level, usb, mv}`.
