# Lua API nilka

Lua 5.4. Скрипт запускається з файлового менеджера (тап на `.lua`), з консолі (`lua FILE [ARG...]`) або
з REPL (`lua`). `require` шукає в папці скрипта, `/usr/lib` (бібліотеки пакетів), `/rom/lua` (вбудовані в прошивку, напр.
`getopt`), `~/lib` і поточній папці — системні раніше за ті, куди пише звичайний користувач.
Шляхи — «пристроєві»: `/flash/...`, `/sd/...`; відносні — від папки скрипта.

Скрипт виконується НЕ в потоці інтерфейсу: можна крутити власний цикл. Home (свайп знизу догори) закриває полотно, як Back;
Settings (свайп справа наліво) відкриває налаштування поверх (з `capture_back` — обидва йдуть у гру). Кнопки C і D на Лілці
в полотні завжди належать скрипту (`controller`); Home / Settings з кнопок — Select+C / Select+D (працюють завжди). Back (свайп від верху на Knob,
B на Лілці) закриває полотно і зупиняє скрипт.

**Стиль API.** Модуль — за темою (`wifi`, `battery`, `time`, `fs`...), а не все в `sys`. Значення — функція `x()`,
запис — `set_x(v)`; прапорець — `enabled()` / `set_enabled(v)`. Чи є залізо — поле `available` модуля (виняток — `serial`:
там `available()` — кількість байтів, як в Arduino, а наявність — `serial.supported`). Окремі значення + `status()` — усе
разом таблицею. Імена — snake_case. Службове (лише для системних застосунків) — з `_`. Сумісність з Keira — свої імена.

**Сервіси** — фонові скрипти (див. розділ [service](#service--фонові-сервіси)). **Пакети** — zip з застосунком, перекладами, ярликами й сервісами (див. [pkg](#pkg--пакети)).

**Аргументи** — глобальна `arg` (`arg[0]` — шлях скрипта, `arg[1]...`) і `...` головного чанка. Звідки:
`lua FILE A "B C"` в оболонці; ярлик робочого столу — другий рядок файлу `.link` (`desktop.add(target, "A \"B C\"")`);
сервіс — `exec=/шлях/x.lua A "B C"` або `service.add(script, name, {args = {"A", "B C"}})`.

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

`nilka.gui` — скрипт запущено з екрана (робочий стіл, Files, Settings, шпалери); `false` — з оболонки, telnet, cron,
сервісом. `nilka.screen` — скрипт може показувати на екрані пристрою: запущено з екрана, сервіс з `screen=yes` або
`lua --screen` (лише root). Без цього полотно (`display.*`, `controller.*`), `ui.Menu` і `statusbar.add` — помилка
«graphical app — start it from the screen», а діалоги `ui.*` — текстом у термінал того, хто запустив (див. «ui»).
`nilka.need_gui()` — необов'язкова рання перевірка: без `nilka.screen` — «NAME: graphical app, start it from the screen»
і вихід з кодом 1 ще до будь-яких дій.

Якщо `nilka.update`/`nilka.draw` визначені, після основного коду ОС сама крутить цикл кадрів.

### Збереження стану
`state` — таблиця з файлу стану (`return {...}`), або `nil`, якщо файлу немає
(пишіть `state = state or {...}`). Зберігається автоматично при виході, навіть після помилки.
Файл — `state` у папці застосунку (див. нижче). Поки його немає, читається старий `<скрипт>.state` поруч зі скриптом.
`state.save([path])`, `state.load([path]) -> bool`, `state.reset()`.

### Папка застосунку (appdata)
Усе, що застосунок зберігає, лежить у `~/appdata/<шлях скрипта без розширення>` (домашня папка користувача;
root — інтерфейс, сервіси, `sudo` — від імені `nilka`, тож це та сама папка; переживає перезапис flash):

```
/flash/lua/bounce.lua            -> /home/nilka/appdata/flash/lua/bounce/
/usr/apps/asteroids/asteroids.lua -> /home/nilka/appdata/usr/apps/asteroids/   (застосунок-папка: ім'я = папка)
    state     — таблиця state
    config    — значення @config
    data/     — власні файли застосунку: fs.data_dir()
```

`fs.data_dir([script]) -> path` — папка `data/` (створюється); без аргументу — для поточного скрипта,
з аргументом — іншого (`fs.data_dir("/flash/lua/tracker/tracker.lua")`). `fs.app_dir([script])` — сама папка застосунку (лише шлях, не створює).
Без картки (`/home` недоступна) — `/flash/appdata/<користувач>/...`.
Папка з'являється лише тоді, коли застосунку є що зберегти: `state` (непорожній), налаштування (`@config`) чи
`fs.data_dir()`; порожні папки в appdata прибираються при старті.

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
-- @requires screen wifi
```

- `@icon` — картинка PNG/BMP/JPEG (шлях відносно скрипта або абсолютний; зменшується під рядок меню) або назва
  символу: `home`, `settings`, `bell`, `wifi`, `gps`, `audio`, `video`, `image`, `play`, `tint`, `envelope`,
  `bluetooth`, `charge`, `game`... Без `@icon` — ▶. Назва й іконка — на робочому столі (у Files — ім'я файлу).
- `@config KEY TYPE "Назва" [default=...] [help="..."]` — поле налаштувань. Типи: `text` (`maxlen=`), `password`,
  `bool` (`default=true`), `select` (`options=a,b,c`), `number` (`min= max= step= unit=`), `color` (`default=#2E9BFF`),
  `pin` (`need=in,out,adc,pwm`) — пін плати чи модуля розширення з переліку дозволених; значення — назва для `ext.*`
  (`"P3"`, `"EXT 4"`) або `""`.
  Довгий список — `select from=regions.lua`: файл поруч зі скриптом, лише дані:
  `return {{"31", "м. Київ"}, {"14", "Київська обл.", {{"73", "Білоцерківський р-н"}, ...}}}` — значення, назва і, якщо треба,
  підсписок (відкривається другим кроком; перший пункт у ньому — сама група). Типово — порожнє значення.
- `@requires CAP...` — потрібне залізо (див. `sys.has`; `a|b` — будь-що з двох). Чого немає — робочий стіл скрипт
  не показує, Files перед запуском питає «Запустити все одно?», деталі показують «Немає на пристрої».
- Довгий тап по скрипту (Files — деталі, робочий стіл) — назва, автор, версія, опис, «Налаштування» і
  «Скинути стан» (якщо є збережений `state`; з підтвердженням — видаляє файл стану).
  Там кожне поле редагується (енкодер / ←→ для чисел), довгий тап на полі — `help`; «Скинути до типових».
- У скрипті — глобальна таблиця `config` (`config.port` — число, `bool` — true/false, `color` — 0xRRGGBB,
  решта — рядки). Значення зберігаються в файлі `config` папки застосунку (рядки `key=value`), поруч зі `state`.
- `ui.config() -> changed` — відкрити ці налаштування зі скрипта; після закриття `config` перечитано.

### Переклади
Тексти пишуться англійською, переклади — окремими файлами поруч зі скриптом. Ключ — сам англійський текст
(як gettext); перекладу немає — показується англійський:

```lua
display.text(_("Score: %d", score), x, y)     -- _(s, ...) = string.format(переклад(s), ...)
ui.menu(_("Craters"), { _("Continue"), _("Exit") })
if nilka.lang == "uk" then ... end            -- мова системи: "en" | "uk"
```

```
craters/craters.lua
craters/lang/uk.lua        return { ["Score: %d"] = "Рахунок: %d", ["Craters"] = "Кратери", ... }
bin/lc.lua
bin/lang/lc.uk.lua         -- кілька скриптів в одній папці: lang/<скрипт>.<мова>.lua (має перевагу)
```

Англійського файлу не треба. Той самий файл перекладає маніфест: `@name`, `@desc`, назви, `help`, `unit` і
варіанти `select` у `@config` (значення в `config` лишаються англійськими) — ключем є англійський текст з маніфесту.
Файл перекладу — лише дані (виконується без доступу до функцій). Увага: `for _, v in ipairs(t)` затіняє `_` —
пишіть `for _i, v in ...`. Системні застосунки (`/rom`) ще й беруть переклад зі словника ОС, якщо в їхньому `lang/` його немає.

## service — фонові сервіси

Будь-який скрипт можна запустити як сервіс: він працює у фоні у своєму таску, переживає закриття застосунків,
стартує при ввімкненні (якщо `enabled`) і перезапускається за політикою. `print` і помилки — у системний лог
з префіксом `[ім'я]` (`service NAME log`, `dmesg`). Сервіс може відкрити полотно, як звичайний скрипт.

Додати: `service add -u nilka /flash/lua/heartbeat.lua` в оболонці, Settings -> Застосунки -> Сервіси -> Додати, або
`service.add(path, name, {user = "nilka"})`. Сервіс від root запускається лише зі скрипта в папці, куди пише тільки root
(`/usr`, `/etc`, `/rom`, домашня root; пакети ставлять у `/usr/apps`) — інакше звичайний користувач підмінив би скрипт
або поклав поруч модуль для `require`. Скрипт з `/flash/lua`, `/sd`, `/home/...` — лише з `user=`.
Опис — файл `/etc/services.d/NAME` (можна писати руками, потім `service reload`):
```
exec=/flash/lua/heartbeat.lua
enabled=yes             # запускати при старті
restart=on-failure      # no | on-failure | always — пауза 5..60 с (подвоюється)
desc=Мій сервіс         # необов'язково; інакше @desc / @name маніфесту
user=nilka              # від чийого імені (права на файли й дії); за замовчуванням root (лише системні папки)
screen=yes              # може показувати на екрані (полотно, діалоги з [ім'я]); без — діалоги дають nil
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
| `service.set_status(text)` | рядок стану (видно в `service`, Settings -> Застосунки -> Сервіси) |
| `service.list() -> {name...}` | працюючі Lua-сервіси (як у Keira) |
| `service.all() -> {{...}}` | усі сервіси: `name desc status state builtin enabled running can_stop` (+ Lua: `script args restart restarts uptime pid since` — `since` — секунд від зміни стану) |
| `service.info(name) -> {...} \| nil` | один сервіс |
| `service.start/stop/restart(name)` | `true` або `nil, помилка`; працює і з вбудованими (`wifi`, `ssh`, `telnet`, `ftp`, `web`, `cron`) |
| `service.enable/disable(name [, now])` | як systemctl: Lua — лише автозапуск, `now` — ще й запустити/зупинити; вбудовані — увімк./вимк. |
| `service.add(script [, name [, opts]]) -> name` | новий сервіс (за замовчуванням увімкнений і запущений); `opts`: `args` (рядок або список), `enabled`, `start`, `restart`, `desc`, `user` |
| `service.remove(name)` | зупинити й видалити опис |
| `service.set_restart(name, policy)` | `no` / `on-failure` / `always` |
| `service.wait_stopped(name [, ms]) -> bool` | дочекатися зупинки Lua-сервісу (за замовч. 6000 мс) |
| `service.reload()` | перечитати `/etc/services.d` |

Приклад — `data/lua/heartbeat.lua` (лог у `fs.data_dir()`, статус, `on_stop`).

## pkg — пакети

Пакет — zip-архів: `install.lua` + файли застосунку. Встановлення — з репозиторію `pkg install NAME`, з файлу
`pkg install FILE.zip`, Settings -> Застосунки -> Пакети -> Встановити з файлу, тап на `.zip` у Files, або `pkg.install(path)`.
Settings -> Застосунки -> Пакети — те саме, що команда `pkg`: встановлені (зі стрілкою, якщо в репозиторії новіша; сторінка пакета —
відкрити, налаштування, «Оновити до», залежності, «Потрібен для», видалити з попередженням), «Доступні» (пакети
репозиторіїв; ⚠ — бракує заліза, встановлення лише після підтвердження), «Оновити все», «Оновити списки».
Застосунок ставиться в `/usr/apps/NAME`, команди з `bin/` архіву — у `/usr/bin` (це `PATH`), бібліотеки з `lib/` —
у `/usr/lib` (ця папка є в `package.path` кожного скрипта, тож `require("NAME")` працює звідусіль). `/usr` — `/sd/usr`,
без картки `/flash/usr`; пише лише root. `pkg.dirs()` -> `{apps, bin, lib, themes, statusbar, keyboards}` (і в хуках). Теми з `themes/` архіву — у
`/usr/share/themes`; у `install.lua` такого пакета `kind = "theme"` — «Ще теми» в налаштуваннях
показують лише їх. Віджети статусбару з `statusbar/` архіву — у `/usr/share/statusbar` (див.
[statusbar](#statusbar)); після встановлення / видалення статусбар перечитує їх сам.

### Теми

Тема — папка з `theme.lua` і файлами (шпалери, мініатюра). `theme.lua` — лише дані: читається в порожньому оточенні
(без функцій, з обмеженням кроків), тож тему з будь-якого репозиторію ставити безпечно; код може бути лише в
Lua-шпалерах теми — вони виконуються як звичайні шпалери, від імені користувача.

```lua
return {
  name = {en = "Dawn", uk = "Світанок"},     -- або рядок
  base = "light",                             -- dark | light: основа і типові кольори
  colors = {primary = 0xE0703A, secondary = 0x5B9A6A, text = 0x2A1E16, text_dim = 0x6E5A4C,
            surface = 0xFFF6EE, surface2 = 0xF3DCC8,    -- чого немає — з base
            move = 0x5B9A6A, move_text = 0xFFFFFF},     -- пункт під час перенесення: підкладка (типово secondary) і текст (типово чорний / білий)
  highlight = true,                           -- вибраний пункт меню: підкладка кольору primary (типово); false — лише текст primary
  screensaver = {file = "stars.lua", minutes = 2},     -- заставка: .lua, картинка або GIF; нічого — без заставки
  wallpaper = {file = "wallpaper.jpg", fit = "fill"},  -- або {script = "stars.lua"}, {color = 0x102030}, нічого — без шпалер
  fonts = {[14] = "font14.fnt", [20] = "font20.fnt", [28] = "font28.fnt", [48] = "font48.fnt"}, -- шрифти інтерфейсу
  preview = "preview.png",                    -- мініатюра (типово preview.png, якщо є)
  sounds = {                                  -- системні звуки (див. sounds); чого немає — звук ОС
    notify = "n:d=16,o=6,b=200:e,g,c7",       -- рядок — RTTTL
    screenshot = {file = "sounds/shot.wav", rtttl = "s:d=32,o=7,b=240:c", wave = "triangle"}, -- файл; RTTTL — для баззера
  },
}
```

Де шукаються (перша з тим самим іменем папки перемагає): `~/.local/share/themes`, `/usr/share/themes` (пакети),
`/rom/share/themes` (вбудовані `dark`, `light`). Вибір (Settings -> Екран -> Тема) — особистий, ставить кольори й шпалери
теми; шпалери потім можна змінити окремо.

Шрифти — по файлу на розмір інтерфейсу (14, 20, 28, 48; можна не всі). Файл `.fnt` робить `tools/mkfont.py` з TTF/OTF, BDF
або шрифту u8g2; чого в ньому немає (значки, рідкісні знаки), береться з Montserrat. Діють у всьому інтерфейсі й віджетах
статусбару; `display.text` у застосунках — завжди Montserrat (щоб не зсувалась їхня розкладка). Статусбар і повідомлення — темні пігулки в будь-якій темі.

### Розкладки клавіатури

Розкладка екранної клавіатури — один Lua-файл лише з даними (як тема: без функцій, порожнє оточення). Ім'я файла — її id:

```lua
-- ~/.local/share/keyboards/de.lua
return {
  name = "Deutsch", short = "deu",             -- назва в налаштуваннях; підпис на кнопці перемикання (до 4 літер)
  rows = {"qwertzuiopü", "asdfghjklöä", "yxcvbnmß.-"},  -- сітка прямокутного екрана: 1..4 ряди до 14 символів
  ring = "abcdefghijklmnopqrstuvwxyzäöüß",     -- кільце круглого екрана (до 48 символів); немає — rows підряд
  upper = {["ß"] = "ß"},                       -- великі літери, яких система не виведе сама (латиницю й кирилицю — виведе)
}
```

Цифри, розділові знаки й службові кнопки — спільні для всіх. Де шукаються (перша з тим самим ім'ям перемагає):
`~/.local/share/keyboards`, `/usr/share/keyboards` (пакети: папка `keyboards/` архіву, `kind = "keyboard"` в `install.lua` —
тоді пакет видно в «Ще розкладки»), `/rom/share/keyboards` (вбудовані `en`, `uk`). Нова працює одразу; зайві вимикають у
Settings -> Система -> Клавіатура. На клавіатурі перемикає кнопка з короткою назвою поточної розкладки; вона запам'ятовується,
а паролі завжди починають з `en`. Символи мають бути в шрифті інтерфейсу: вбудований має латиницю (Latin-1: ä ñ é) і
кирилицю, а польської, чеської, турецької (ą ł ř ğ) — ні.

`keyboard.layouts() -> {{id, name, short, enabled}...}`, `keyboard.set_enabled(id, bool) -> bool` (`false` — немає такої або
вона остання ввімкнена) — особисте налаштування.

Бібліотека — пакет лише з `lib/`. Застосунок оголошує `depends = { "mylib>=1.0" }`: `pkg install` ставить/оновлює
ланцюжок залежностей (напр. застосунок -> бібліотека -> її бібліотека), `pkg remove` відмовляє, поки від пакета хтось залежить (`-f` — все одно), `pkg autoremove`
прибирає бібліотеки, які більше нікому не потрібні; `pkg info` показує «Needed by».

Залізо: `requires = { "screen", "wifi", "uart|ext" }` (імена — як у `sys.has`, `|` — будь-що). Чого немає —
`pkg install` відмовляє «NAME needs keys» (`-f` — все одно встановити), `pkg search` позначає такі пакети `[-]`,
`pkg info` показує «Requires» і чого бракує. `tools/build.py` переносить поле в індекс.

Репозиторії — `/etc/pkg/sources.list` (рядок — базовий URL, `#` — коментар; при першому запуску pkg створює файл
з https://github.com/drronnie85/nilka_pkgs — `raw.githubusercontent.com/drronnie85/nilka_pkgs/main`; правити руками
або `pkg source add|rm URL`). У корені репозиторію — `index.lua`, лише дані:

```lua
return { packages = {
    { name = "lc", version = "1.1", title = { en = "...", uk = "..." }, desc = ..., author = ..., depends = { ... },
      requires = { "screen" },
      file = "pkgs/lc-1.1.zip", size = 8726, sha256 = "..." },   -- пакет: BASE .. "/" .. file
} }
```

`pkg update` кладе індекси в `/var/lib/pkg/lists/`; `pkg install NAME` бере найновішу версію з усіх джерел, ставить
залежності, перевіряє розмір і sha256. Свій репозиторій — та сама структура (`tools/build.py` у nilka_pkgs збирає
архіви й індекс), додати — `pkg source add URL`.

```
hello-1.0.zip
  install.lua
  app/hello.lua           -> /usr/apps/hello/hello.lua
  app/beat.lua
  app/lang/uk.lua         -- переклади (див. «Переклади»)
  bin/hi.lua              -> /usr/bin/hi.lua (команда оболонки `hi`; лише типове встановлення)
  keyboards/de.lua        -> /usr/share/keyboards/de.lua (розкладка клавіатури)
  lib/hello_util.lua      -> /usr/lib/hello_util.lua (require("hello_util") з будь-якого скрипта)
```

```lua
-- install.lua: поля читаються в пісочниці (без ФС), функції — хуки під час дії
return {
    name = "hello", version = "1.0",                 -- обов'язкові; name: a-z 0-9 - _ .
    title = { en = "Hello", uk = "Привіт" },          -- рядок або за мовами; так само desc
    desc = "Example package", author = "nilka",
    main = "hello.lua",                              -- головний скрипт (Settings -> Застосунки -> Пакети -> Відкрити)
    depends = { "other>=1.2" },                      -- >= > = <= <; немає — відмова (pkg install --nodeps)
    requires = { "screen", "uart|ext" },             -- залізо (sys.has); немає — відмова (pkg install -f)
    -- Без install() — типова дія: app/ -> app_dir, desktop -> ярлики, services -> сервіси:
    desktop = "hello.lua",
    services = { { name = "hello-beat", script = "beat.lua", enabled = false, restart = "on-failure" } },

    install = function(pkg)                          -- нове встановлення
        pkg.copy("app")                              -- app/ -> pkg.app_dir
        pkg.desktop("hello.lua")
        pkg.service("hello-beat", "beat.lua", { enabled = false })
    end,
    upgrade = function(pkg, old) ... end,            -- замість install() при оновленні; немає — install()
    remove = function(pkg) ... end,                  -- перед видаленням файлів
}
```

У хуках `pkg` — таблиця дії: `name`, `version`, `app_dir`, `dirs()`, `old_version` (оновлення), `lang`, і функції
(відносні шляхи призначення — від `app_dir`; повертають `true` або `nil, помилка`):

| | |
|---|---|
| `pkg.copy(src [, dst])` | файл або папку з архіву (`"app"`, `"extra/x.lua"`; `"."` — увесь архів) |
| `pkg.write(dst, text)` | записати файл |
| `pkg.mkdir(dst)` | створити папку |
| `pkg.desktop(target [, args])` | ярлик на спільному робочому столі `/home/public/desktop` — бачать усі (з аргументами запуску) |
| `pkg.service(name, script [, opts])` | сервіс (як `service.add`; той самий name — перезаписується); `opts` (і записи `services`): `args restart desc enabled user screen` |
| `pkg.read(name)`, `pkg.exists(name)`, `pkg.files()` | читати архів |
| `pkg.log(...)` | повідомлення (у консоль / лог) |

Усе створене цими функціями записується в `/var/lib/pkg/NAME.list` і прибирається при видаленні (папки — лише
створені пакетом і порожні; `app_dir` — цілком). Оновлення: та сама або старіша версія — відмова (`pkg install -f`);
новіша — зупинити сервіси пакета, видалити старі файли, `upgrade()`/`install()`, сервіси, яких більше немає, прибрати.
Дані застосунку (`~/appdata/...` усіх користувачів) не чіпаються; видалити їх — `pkg purge NAME` або «Видалити також дані?» у Settings.

Зібрати пакет на ПК: `python tools/mkpkg.py packages/hello` -> `build/packages/hello-1.0.zip`. Приклад — `packages/hello`.

Lua API менеджера:

| | |
|---|---|
| `pkg.list() -> {{name, version, title, desc, author, main, app_dir, depends, requires}...}` | встановлені |
| `pkg.info(name \| "x.zip") -> {...} \| nil, err` | встановлений пакет / поля архіву |
| `pkg.files(name) -> {"f /шлях", "d /папка", "s сервіс"...}` | що належить пакету |
| `pkg.install(zip [, force \| {force, nodeps, source}]) -> true \| nil, err` | встановити / оновити (source — що записати як джерело, напр. URL) |
| `pkg.owner(path) -> name \| nil` | якому пакету належить файл |
| `pkg.data_dirs(name) -> {шлях...}` | наявні папки даних застосунку (`~/appdata/...` усіх користувачів) |
| `pkg.remove(name [, purge]) -> true \| nil, err` | видалити (purge — і дані) |
| `pkg.compare(a, b) -> -1 \| 0 \| 1` | порівняти версії ("1.10" > "1.9") |
| `pkg.dep("uart>=1.1") -> "uart", ">=", "1.1"` | розібрати залежність (без версії — лише ім'я; не залежність — nil) |
| `pkg.satisfies(version, op, ver) -> bool` | чи підходить версія (`op` nil — будь-яка) |
| `pkg.needed_by(name) -> {...}` | встановлені пакети, що від нього залежать |

## desktop — робочий стіл

| | |
|---|---|
| `desktop.add(target [, args]) -> шлях .link \| nil, err` | ярлик у `~/desktop` (`/home/nilka/desktop`) (файл `.link`: 1-й рядок — ціль, 2-й — аргументи) |
| `desktop.remove(target \| ярлик) -> n` | прибрати ярлики на ціль |
| `desktop.list() -> {{file, target, args}...}` | усе на робочому столі |
| `desktop.has(target) -> bool` | |

## display — полотно

Без екрана (headless) `display`, `image` і `controller` — таблиці з `available = false` і `width = height = 0`: будь-яка
функція дає помилку «no screen on this device»; діалоги `ui.*` — текстом у термінал (див. «ui»). Яскравість — файл `/sys/class/backlight/lcd/brightness` (`io.open`, docs/shell.md).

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
| `display.symbol(name) -> str \| nil` | значок LVGL за назвою (`"wifi"`, `"battery"`, `"charge"`... — як `@icon`) для `display.text` |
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
`sys.info() -> {chip, cores, mhz, flash, psram, heap_free, heap_total, psram_free, mac, os, version, compiler, lvgl,
  reset_reason, width, height, round, sd}`,
`sys.heap() -> {ram = {total, free, min, block}, psram = {...}}` (min — найменше вільне з початку роботи, block — найбільший блок),
`sys.tasks() -> {{id, name, core, priority, stack, stack_free, psram, runtime}...}, total_runtime` (таски FreeRTOS; CPU% —
  різниця `runtime` / різниця `total_runtime` між двома викликами; у симуляторі — порожньо),
`sys.inputs()` (`"touch, encoder"`), `sys.audio()` (`"i2s, buzzer, vibro"`),
`sys.reboot()`,
`sys.syslog()` — текст системного журналу поточного запуску (як `dmesg`),
`sys.screenshot([path]) -> path | nil, err` — PNG екрана (за замовчуванням `~/screenshots/ДАТА_ЧАС.png`),
`sys.manifest([path]) -> {name, title, desc, author, version, icon, config, requires, runnable, fields} | nil` — маніфест
скрипта (перекладений; без path — цей; `config` — кількість полів `@config`, `fields` — самі поля: `{key, type, label,
default, help, unit, min, max, step, maxlen, options, option_labels}`),
`sys.app_config([script]) -> {key = "значення"}` — збережені налаштування (рядками), `sys.set_app_config(script | nil, key,
value) -> значення | nil, err` — записати одне (приводиться до типу поля),
`sys.factory_reset([keep_wifi]) -> bool` — скидання з перезавантаженням (команда `reset`, лише root).

Змінні середовища: `os.getenv(name) -> string | nil`, `sys.env() -> {NAME = value, ...}` (копія). Скрипт, запущений
з оболонки (`lua x.lua`, `x.lua`, telnet / COM), бачить її змінні (`export`); інакше — типові `HOME PATH USER SHELL TMPDIR`.
`PWD` — поточна папка.

`os.exit([code])` — завершити скрипт; код іде в `$?` оболонки (`true`/без аргументу — 0, `false` — 1). Помилка Lua — `$?` = 1.

## users — користувачі й групи

Див. [shell.md](shell.md#користувачі): хто що може. Обмеження середовища (щоб скрипт не обійшов права): бібліотеки
`debug` немає; `load`/`loadfile`/`dofile`/`require` — лише текст (байткод — помилка), C-модулів і `package.loadlib` немає;
`io.input`/`io.output` з іменем файлу — через ту саму перевірку, що й `io.open`; `ui.launch`/`ui.open` — лише застосунки,
запущені з екрана (`nilka.gui`), або root; `ui.open("text", path)` — лише файл, який скрипт може прочитати. Скрипт працює від імені того, хто його запустив (оболонка —
користувач сеансу; застосунок з екрана — `nilka`; сервіс — `user=`). Системні дії (`sys.reboot`, `prefs.set/remove/clear`,
`wifi.set_enabled/connect/...`, `service.start/stop/add/...`, `pkg.install/remove`, `ext.pair/...`, `users.add/...`) —
лише root, інакше помилка «permission denied (need root)»; запис у системні папки — `nil, "...: Permission denied"`.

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
`fs.remove(p)`, `fs.remove_all(p)` (папка з усім вмістом), `fs.rename(a, b)`, `fs.path(p)` (абсолютний), `fs.cwd()`, `fs.data_dir([script])`, `fs.app_dir([script])`
(див. «Папка застосунку»), `fs.info(path) -> {total, used, free} | nil` — місце на томі (байти, числа з рухомою комою),
`fs.home()` — куди вказує `/home`, `fs.set_home(path) -> bool` — лише на /sd чи /flash (root).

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

- `wifi.enabled()`, `wifi.set_enabled(bool)`;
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

## Залізо

- `sys.has("screen" | "uart|ext") -> bool` — чи є залізо (`|` — будь-що з переліченого); `sys.capabilities() -> {...}` —
  що є: `screen round touch encoder keys audio buzzer vibro btaudio wifi sd psram uart` (= `serial`) `ext`.

## Lua-команди оболонки

Скрипт у `PATH` (`/usr/bin:/rom/bin:$HOME/bin`) — звичайна команда: `NAME` замість `lua NAME.lua`.
Системні команди вбудовані в прошивку — `/rom/bin` (лише читання; пакет може поставити свою версію в `/usr/bin` — вона
раніше в `PATH`): `reset`, `pkg`, `service`, `wget`, `curl`, `ping`, `nslookup`/`host`, `nc`, `hostname`, `wifi`, `ifconfig`,
`ext`, `top`, `crontab`, `prefs`, `screenshot`, `lscpu`, `lshw`, `neofetch`, `less`/`more`, `md5sum`,
`sha256sum`, `cksum`, `base64`, `hexdump` — їхній код можна брати за приклад.

- `arg[1..n]` — аргументи, `arg[0]` — шлях скрипта.
- `print` / `io.write` / `io.stdout:write` — stdout (конвеєр, `>`); `io.stderr:write` — помилки (`2>`, `2>&1`).
- `os.exit([code])` — `$?`; помилка Lua — 1.
- stdin з конвеєра чи `<` — `io.read` / `io.lines()` (кінець — `nil`).
- `os.execute(cmd) -> true|nil, "exit", code` — команда оболонки в новій оболонці (cwd і змінні — копії); вивід — у
  stdout скрипта. `os.execute()` -> `true`.
- `io.popen(cmd [, "r"]) -> file` — виконує команду одразу, вивід читається з пам'яті (`read("a"|"l"|"L"|"n"|N)`,
  `lines()`, `seek`); `io.popen(cmd, "w")` — записане (`write`) іде команді як stdin при `close()`.
  `close() -> true|nil, "exit", code`. Без `close()` команда з `"w"` не виконається.

### getopt — розбір аргументів

```lua
local getopt = require("getopt")
local opts, args = getopt(arg, {
    usage = "copy [OPTIONS] SRC DST",     -- перший рядок довідки; ім'я програми — перше слово
    desc  = _("Copy files"),
    {"r", "recursive", _("copy folders too")},
    {"o", "output", _("write to FILE"), arg = "FILE"},     -- -o F, -oF, --output F, --output=F
    {"v", "verbose", _("more output"), count = true},       -- -vvv -> 3
    {"I", "include", _("add a path"), arg = "DIR", multi = true}, -- кілька разів -> список
    {nil, "dry-run", _("only show")},                       -- лише довге: opts.dry_run
    {"m", "mode", _("mode"), arg = "M", default = "fast"},
    min = 2, max = 2,                                       -- скільки позиційних
})
```

Ключ в `opts` — довге ім'я (дефіси -> `_`), інакше коротке. Короткі можна склеювати (`-rv`), `--` — далі все позиційне.
`-h`/`--help` (якщо не зайняті) — довідка і `os.exit(0)`; помилка — повідомлення в stderr і `os.exit(2)`.
`getopt.parse(arg, spec) -> opts, args | nil, err` — без виходу; `getopt.help(spec) -> текст`.

### termui — повноекранні консольні програми

`local tu = require("termui")` (`/rom/lua`, на ньому `less` і пакет `nano`): `tu.next(s, i)` / `tu.prev(s, i)` — межі символів
UTF-8, `tu.col(s, i)` — видима ширина до байта `i` (табуляція — до кратного 4), `tu.clip(s, off, w)` — шматок рядка з
видимого стовпця, `tu.prompt(row, question) -> text | nil` — запит унизу екрана (Esc/^C — nil), `tu.lines(text) -> {рядки}, \n_в_кінці`,
`tu.char(key)` — клавіша є друкованим символом.

## Консольні програми: io.read і term

Скрипт, запущений з консолі (telnet або USB-COM: `lua FILE`, `FILE.lua`, команда з `PATH`), читає клавіатуру
термінала — можна писати інтерактивні текстові програми й ігри (приклад — `data/lua/termdemo.lua`).

- `io.read([fmt...])` — `"l"` рядок (за замовчуванням), `"L"` з `\n`, `"n"` число, `"a"` усе до ^D, число —
  стільки символів. Відлуння й Backspace робить nilka; ^D на порожньому рядку — `nil` (кінець вводу), ^C — переривання.
  `io.lines()` без файлу — рядки з термінала. Без термінала (запуск з Files) `io.read` відкриває діалог вводу.
  У конвеєрі (`cat data.txt | lua filter.lua`) `io.read`/`io.lines()` читають stdin без відлуння, `print` — у наступну
  стадію; `io.read("a")` віддає stdin конвеєра байт у байт (для хешів, base64). Кожен запущений скрипт видно в `ps`;
  `kill PID` перериває його (як ^C).
- `term.isatty([fd = 1])` — `0`: ввід з термінала (не конвеєр), `1`: вивід на термінал (не `|` і не `>`);
  `term.stdin()` -> `"tty"` / `"pipe"` / `"none"` (немає вводу: фонова команда `&`, запуск з Files — `io.read` відкрив би діалог).
- `term.available` — є термінал (інакше `getkey` — помилка).
- `term.getkey([timeout_ms]) -> key | nil` — одна клавіша без Enter; `nil` — час вийшов (`0` — лише перевірити).
  Клавіші: символ (`"a"`, `"я"`, `" "`), `"enter"`, `"backspace"`, `"tab"`, `"esc"`, `"up"`, `"down"`, `"left"`,
  `"right"`, `"home"`, `"end"`, `"pgup"`, `"pgdn"`, `"insert"`, `"delete"`, `"f1"`..`"f12"`, `"ctrl+a"`..., `"alt+x"`;
  `"resize"` — вікно термінала змінилось (telnet повідомляє розмір сам): `term.size()` уже новий, перемалюйте екран.
- `term.readline([prompt]) -> text | nil` — як `io.read()`, з підказкою.
- `term.getpass([prompt]) -> text | nil` — рядок без відлуння (пароль; за замовч. підказка "Password: ").
- `term.write(...)` — без переведення рядка (як `io.write`).
- `term.clear()`, `term.clear_line()`, `term.move(col, row)` (з 1), `term.cursor(show)`, `term.alt_screen(on)` —
  окремий екран (як у `vim`/`top`: після виходу повертається попередній вміст).
- `term.color(fg [, bg])` — назва (`"red"`, `"bright_green"`, `"default"`...), `0..255` (палітра 256) або `0xRRGGBB`;
  `term.style("bold", "underline", "reverse", "dim", "italic", "blink", "reset")`, `term.reset()`.
- `term.size() -> cols, rows` — з telnet — розмір, що повідомив клієнт (`$COLUMNS`/`$LINES`), інакше питає термінал
  (немає відповіді — 80, 24).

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
- `ui.config([script]) -> changed` — налаштування скрипта з `@config` (див. «Маніфест і налаштування»; без аргументу — цього);
- `ui.pick_number(title, value [, {min, max, step, unit, help, preview}]) -> number | nil` — число (енкодер / ←→, тап — OK;
  `preview = "brightness"` — яскравість змінюється наживо);
- `ui.view_text(title, text)` — прочитати довгий текст (тап / Back — закрити);
- `ui.require_admin(fn, ...) -> true, результати fn | false` — як pkexec: `fn` виконується від root. Системні
  застосунки (`/rom`) пускає як екран (сеанс із sudo або пароль root за останні 5 хв), решту — лише з паролем root;
- `ui.notify(text [, ms [, kind]])` — не блокує; `kind`: `"info"` (звук `notify`), `"error"` (звук `error`), `"silent"`.

Діалоги блокують скрипт до відповіді; Back — `nil`.

Де з'являються діалоги:
- скрипт із правом на екран (`nilka.screen`) — на екрані; сервіс з `screen=yes` — з `[ім'я]` у заголовку (і в `ui.notify`);
- інакше, якщо є термінал (telnet, консоль) — текстом у ньому: `alert` — Enter; `ask` — `[Y/n]` (y/yes/т/так, n/no/н/ні;
  Enter — типова відповідь); `input` — рядок (Enter — `default`; `masked` — без відлуння); `menu` — нумерований список
  (номер; Enter — назад); `pick_number` — число в межах (Enter — поточне); `pick_file/pick_folder` — шлях (відносний — від
  `dir`), перевіряється наявність і розширення; `pick_color` — `#RRGGBB`; `view_text` — друкує; `notify` — у stderr;
  `config` — нумерований список полів; `require_admin` — лише root (інакше — «run with sudo», `false`);
- без екрана і без термінала (сервіс без `screen=yes`, cron, `nohup`) — `nil` і запис у журнал.

### ui.Menu — екрани застосунку

Меню як об'єкт: заголовок (на круглому — дугою вгорі, на прямокутному — смужка), пункти зі значенням праворуч,
іконки, роздільники, повзунки, оновлення при поверненні, довгий тап. `m:show()` блокує, поки меню не закриють
(Back / `m:close()`); підменю — `show()` іншого меню з колбека.

```lua
local m = ui.Menu(_("Sound"))
local vol = m:slider("volume", _("Volume"), {min = 0, max = 100, step = 5, value = 70, unit = "%"},
  function(m, i, v) audio.set_volume(v) end)  -- на кожну зміну
m:add("bell", _("Mode"), "loud", function(m, i) m:set_value(i, "quiet") end)
m:separator()
m:add("home", _("Close"), function() return true end) -- true — закрити меню
m.on_show = function(m) end      -- відкрили / повернулись з підменю — оновити значення
m.on_menu = function(m, i) end   -- довгий тап / Start на пункті i
m.on_tick = function(m) end      -- раз на m.interval мс (типово 1000), поки меню на екрані
m:show()
```

- `m:add(icon, text [, value] [, fn]) -> i` — `icon`: ім'я (як `@icon`: "wifi", "home", "settings"...), шлях картинки
  або `nil`; `value` — праворуч; `fn(m, i)`;
- `m:slider(icon, text, {min = 0, max = 100, step = 1, value, unit}, fn) -> i` — повзунок прямо в меню (цілі числа):
  на круглому тап / енкодер-клік по пункту вмикає правку — енкодер змінює значення, по краю дуга-шкала (тягнеться
  пальцем), решта пунктів блякне; тап / A / Back — готово. На прямокутному — повзунок у рядку: ←→ змінюють значення
  вибраного пункту, A — правка (↑↓ теж), тач — тягнути. `fn(m, i, v)` — на кожну зміну (зберігати краще не щоразу —
  напр. раз на секунду в `on_tick`); `m:set_value(i, v)` — поставити без виклику `fn`; `m:get(i).value` — поточне;
- `m:separator([text]) -> i` (з текстом — підпис групи), `m:set(i, {text=, value=, icon=, fn=})`, `m:set_value(i, v)`, `m:get(i)`, `m:count()`,
  `m:remove(i)`, `m:clear()`, `m:select(i)`, `m:selected() -> i | nil`, `m:close()`, `m:is_open()`. Пункти можна міняти й до, й під час показу.
- `m:move(i)` — перенесення пункту: він виділений кольорами `move` / `move_text` теми; енкодер / ↑↓ міняють його місцями з сусідом
  (роздільник — теж сусід), тап / A / Back — готово. `m.on_move(m, from, to)` — після кожного кроку (`m.items` уже
  переставлено), `m.on_move_end(m)` — кінець. Зазвичай `m:move` кличуть з `on_menu` (довгий тап / Start).

Системні екрани ОС на Lua лежать у `/rom/apps` (settings — корінь налаштувань, about, bluetooth, extension, packages,
servers, services, sound, statusbar, wallpaper, wifi); запускаються без консолі і починаються з `nilka.need_gui()`
(з оболонки не запускаються). `m.settings = true` — меню є коренем налаштувань (жест «налаштування» повертає до нього).

### Екрани ОС (для системних застосунків)

- `ui.launch(path [, arg...])` — Lua-застосунок без консолі (той самий, поки працює, вдруге не запускається);
- `ui.open(what [, arg]) -> bool` — екран ОС поверх, не чекає: `"files"` path, `"folder_ro"` path (лише перегляд),
  `"volume"` path (властивості тому), `"text"` path, `"usbdrive"`, `"icon"` user (вибір іконки), `"switch_user"`, `"logout"`;
  `ui.can_open(what) -> bool`;
- `ui.tr(text)` — переклад словником ОС;
- модуль `appconfig` (`/rom/lua`, `require("appconfig")`) — екрани Lua-застосунку за маніфестом, блокують скрипт:
  `edit(script) -> changed` (те саме, що `ui.config`), `menu(script)` (меню «Налаштування | Деталі»), `details(script)` (опис, версія, автор, вимоги, папки),
  `reset_state(script [, title])`, `clear_data(script [, title])` (з підтвердженням), `icon(man)`, `about(man)`;
- `ui.user_icon(name)` — іконка користувача для пункту меню;
- `ui.inject(kind, ...)` (root) — подія вводу, ніби від заліза (тести, віддалене керування): `"rotate", n` (енкодер),
  `"key", name` (натиснути й відпустити: up down left right a b c d select start), `"gesture", name [, x, y]`
  (назви — як у `controller`: `"tap"`, `"long_press"`, `"from_top"`, `"top_to_bottom"`...);
- `ui.render_stats() -> frames, avg_ms, max_ms` — кадри LVGL з попереднього виклику (час рендера разом із передачею)
  і скидає лічильники. Замір прокрутки меню: `ui.render_stats() for i=1,12 do ui.inject("rotate", i%2==0 and 1 or -1)
  sys.sleep(500) end print(ui.render_stats())`;
- `ui.brightness() -> %`, `ui.set_brightness(p [, save = true])` — без керованої підсвітки (Лілка) яскравість програмна: темніші пікселі (енергію не економить);
  `ui.rotation() -> 0..3`, `ui.set_rotation(r)`;
- `ui.language() -> "en" | "uk"`, `ui.languages() -> {{code, name, short}, ...}`, `ui.set_language(code [, arg...])` —
  особиста мова сеансу; екрани перебудовуються (лаунчер), скрипт запускається знову з `arg`. Поки він відкриває свої меню,
  на екрані лишається старе; нове з'являється, коли скрипт уже чекає в останньому з них (або за 4 с).
- `ui.theme() -> id`, `ui.themes() -> {{id, name, light, preview, dir}, ...}`, `ui.set_theme(id [, arg...])` — особиста
  тема сеансу (див. [Теми](#теми)): кольори й шпалери теми; перебудування — як у `set_language`.

### Особисті налаштування екрана

Значення — свої в кожного користувача (простір prefs сеансу); змінювати може root або сам користувач сеансу.

- `statusbar.order() -> "id,id,..."`, `statusbar.set_order(s)` — порядок віджетів (див. [statusbar](#statusbar));
- `feedback.volume()`, `feedback.set_volume(0..100)`, `feedback.vibro()`, `feedback.set_vibro(bool)` — гучність ОС і
  віброклац на ввід;
- `screensaver.get() -> {file, minutes, off, screen}` (`file` "" — немає; `off` — за скільки хвилин вимкнути екран, 0 — ніколи;
  `screen` — чи він зараз увімкнений), `screensaver.screen_off()` — вимкнути зараз, `screensaver.set{file, minutes, off}` (файл — `.lua`, як шпалери,
  або bmp/png/jpg/gif; 1..120 хв), `screensaver.show() -> bool` — показати зараз. Будь-який ввід її закриває; поверх
  повноекранних застосунків (ігри, відео) не вмикається.
- `wallpaper.get() -> {mode, fit, color, image, script}`, `wallpaper.set{...}` — змінені поля й одразу перемалювати
  (`image`/`script` вмикають відповідний режим); `wallpaper.modes` (none color image script), `wallpaper.fits`
  (center tile stretch fit fill), `wallpaper.image_exts`; `wallpaper._luma(path) -> 0..255 | nil` (службова) — середня яскравість
  центральної зони картинки (середні 60 %, де меню): застосунок шпалер питає «Ви впевнені?», якщо світла тема на темних
  шпалерах (< 100) чи темна на світлих (> 160).

### btaudio — Bluetooth-колонка

Через міст на співпроцесорі (Knob з прошивкою `btbridge/`); без нього `available()` — false.

- `btaudio.available` (поле), `btaudio.status() -> {state, state_name, peer, peer_name, scanning, revision}` (`state`: idle
  connecting connected streaming; `revision` змінюється з кожною зміною стану чи списку);
- `btaudio.scan()` (~10 с), `btaudio.devices() -> {{addr, name, rssi}, ...}`;
- `btaudio.connect(addr [, name])`, `btaudio.connect_last()`, `btaudio.disconnect()`, `btaudio.forget()` — лише root.

## statusbar

`statusbar.add(text [, "left"|"center"|"right"]) -> w`; `w:set(text)`, `w:remove()` — мітка застосунку (після системних
віджетів групи); прибирається сама, коли скрипт завершився.

**Віджети статусбару** — звичайні Lua-застосунки `<id>.lua` (або папка `<id>/<id>.lua`) у `/rom/share/statusbar`
(вбудовані: memory psram fps clock extension wifi bluetooth battery), `/usr/share/statusbar` (пакети) і
`~/.local/share/statusbar` (свої); однаковий `id` у пізнішій папці замінює раніший. Віджет малює себе сам: `display.*`
на прозорому полотні `display.width` x `display.height` (140 x 18; `display.clear()` без кольору — прозоре), у
`nilka.draw()`; хост обрізає прозорі краї, кладе під кадр пігулку і розставляє (на круглому — згинає по дузі). Нічого
не намалював — віджет схований. Кадр — `nilka.update(dt)` + `nilka.draw()` раз на `1 / nilka.fps` с (за замовчуванням
`nilka.fps = 1`; можна дробове: `0.5` — раз на 2 с); `nilka.init()` — раз на старті. Кожен віджет — свій Lua-стан, усі —
в одному таску "statusbar" від імені користувача сеансу, без екрана й вводу: не спати (`sys.sleep`), довга робота — у фоні
(`http.request`); кадр довший за 3 с або помилка зупиняє віджет на 30 с (журнал `[statusbar] id: ...`). `state` не
зберігається.

Маніфест і налаштування — як у будь-якого застосунку (`@name`, `@icon`, `@desc`, `@config` -> глобальна `config`);
змінили налаштування — віджет перезапускається одразу. Де стоїть віджет — не його справа: це налаштування статусбару
(Settings -> Екран -> Статусбар: підписи «Ліворуч / По центру / Праворуч / Вимкнено», тап — налаштування віджета,
довгий тап — перенести). Новий віджет (з пакета) — у «Вимкнено». Що не влазить — ховається з краю групи, замість нього «...».

```lua
-- @name Uptime
-- @icon refresh
-- @config color color "Color" default=#B0B8C0
nilka.fps = 1 / 60                       -- раз на хвилину

function nilka.draw()
  display.clear()                        -- прозоре
  display.text((sys.millis() // 60000) .. "m", 0, 0, tonumber(config.color:sub(2), 16), 14)
end
```

Значки — `display.symbol(name)` (`"wifi"`, `"battery"`, `"bluetooth"`, `"usb"`, `"charge"`, ... — як `@icon`); індикатори —
`require "indicators"` (`/rom/lua/indicators.lua`): `gauge(x, y, w, h, percent, color)`, `battery(x, y, percent, color,
charging)`, `bars(x, y, lit, color [, off])`. Шрифт — `14` (висота рядка 18 = висоті полотна).

Керування (системні застосунки): `statusbar.widgets() -> {{id, path, name, icon, desc}, ...}`,
`statusbar.layout() -> {left = {id...}, center = {...}, right = {...}}` (особисте; чого немає — вимкнено),
`statusbar.set_layout(t)` — одразу наживо, `statusbar.reload()` — перезапустити всі віджети.
`ui.frames() -> кадрів LVGL, прямих кадрів` — лічильники з початку роботи (віджет FPS).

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
- `rtttl.play(text [, {wave = "sine", output = "auto", volume = 60}]) -> true | nil, err` — мелодія RTTTL
  (рингтони Nokia: `"name:d=4,o=5,b=120:8e6,8p,c#.,2g"` — тривалість, нота a..g/h, `p` — пауза, `#`, октава, `.` — x1.5;
  типово d=4, o=6, b=63). `output`: `"auto"` — динамік, якщо є, інакше баззер; `"speaker"` (тон `wave`) / `"buzzer"`.
  Нова мелодія скасовує попередню. `rtttl.stop()`, `rtttl.playing()`,
  `rtttl.parse(text) -> {{freq, ms}, ...}, name | nil, err`.
- `sounds` — системні звуки (налаштування особисті, Settings -> Звук -> Системні звуки). Події: `notify`, `error`,
  `charge`, `discharge` (USB під'єднали / від'єднали), `battery_low` (15 % і 5 %), `screenshot`, `connect`, `disconnect`
  (BT-колонка, модуль розширення). Звук події: налаштування -> тема (`sounds` у theme.lua) -> вбудований RTTTL ОС.
  Не частіше ніж раз на 2 с на подію; поки грає музика (`audio.stream`) — тиша.
  `sounds.events()`, `sounds.get(ev) -> ""` (з теми) `| "off" | шлях | RTTTL`, `sounds.set(ev, v)`, `sounds.builtin(ev)`,
  `sounds.output()` / `sounds.set_output("auto" | "speaker" | "buzzer" | "off")`, `sounds.play(ev)` (з обмеженнями),
  `sounds.preview(ev [, v]) -> true | nil, err` (одразу; без `v` — що звучить зараз).

Наприкінці скрипта зупиняються звук і вібро, які почав він сам (`audio.stop()` без аргументу — так само лише свої голоси):
сирена сервісу не замовкає, коли закривається гра.

## serial

`serial.supported` — чи є на платі UART (Knob — ні; не `available` — ця назва зайнята Arduino-функцією).
`serial.begin([baud [, config [, rx [, tx]]]])`, `serial.available()`, `serial.read([n])`, `serial.peek()`,
`serial.write(s | byte)`, `serial.print(...)`, `serial.println(...)`, `serial.flush()`, `serial.end()`.

## ext — піни розширення

GPIO, ШІМ, АЦП, I2C, UART — однаково, звідки б не були піни: модуль extbridge по ESP-NOW (Knob) чи роз'єм
розширення Лілки ([протокол](ext-protocol.md), Settings -> Пристрої -> Розширення); обидва — одночасно.

`pin` — назва: `"EXT 4"` (модуль; годиться й `"ext4"`), `"P3"` (плата), `"LED"` (підпис на модулі) або число — GPIO модуля.
Перелік дозволених пінів задає сам пристрій: `ext.pins()`.

| Функція | Опис |
|---|---|
| `ext.available` | є джерело пінів |
| `ext.ready([pin])`, `ext.state()`, `ext.wait([сек [, pin]])` | модуль на зв'язку (пін плати — завжди); `"off"`/`"searching"`/`"connected"`/`"pairing"`; дочекатися (5 с) |
| `ext.info()` | модуль: `{chip, firmware, mac, i2c, uart}` або nil |
| `ext.pins(["in"\|"out"\|"adc"\|"pwm" ...])` | дозволені піни, що це вміють: `{{name, label, module, gpio, input, output, adc, pwm, strapping, used, online}}`; `used` — чим зайнятий (`"uart"`, `"i2c"`, `"pwm"`, `"gpio"`) або nil; модуль не на зв'язку — останній відомий перелік |
| `ext.pin(x)` | повна назва піна (`"ext4"` -> `"EXT 4"`) або nil — такого немає |
| `ext.mode(pin, "in"\|"out"\|"pullup"\|"pulldown"\|"od" [, рівень])` | режим піна |
| `ext.write(pin, 0\|1\|bool [, at])`, `ext.read(pin)` | рівень; `at` — `ext.micros()`, коли перемкнути (точно, за годинником модуля) |
| `ext.pwm(pin, hz, duty)` | ШІМ, duty 0..1 (hz 0 — вимкнути) |
| `ext.adc(pin)` | мВ |
| `ext.watch(pin [, ms])`, `ext.stream(pin, ms)`, `ext.event()` | події зміни піна (антидребезг) / потік АЦП; `{type = "pin"\|"adc", pin, value, time}` або nil |
| `ext.i2c_begin(sda, scl [, hz]) -> bus`, `ext.i2c_end(bus)`, `ext.i2c_scan(bus)`, `ext.i2c(bus, addr, wr, n)` | I2C: транзакція -> статус (0 — ок), прочитане |
| `ext.uart_begin(rx, tx, baud) -> port`, `ext.uart_end(port)`, `ext.uart_write(port, s)`, `ext.uart_available(port)`, `ext.uart_read(port [, n])` | UART; непотрібний пін — `nil` або `""` |
| `ext.keep_open()` | не закривати шини й порти з кінцем скрипта |
| `ext.error()`, `ext.shutdown()` | остання помилка; усі піни — входи |
| `ext.status()` | `{enabled, has_local, state, paired, mac, channel, rtt_ms, sent, resent, received, dropped, pairings}` |
| `ext.set_enabled(bool)` | модуль увімк./вимк. |
| `ext.pair()`, `ext.pair_stop()`, `ext.forget()` | сполучення 60 с (успіх — зріс `status().pairings`) / зупинити / забути модуль |

Помилка — `false`/`nil` і текст у `ext.error()`. Шину чи порт обирає ОС за пінами; закриваються вони з кінцем
скрипта, що відкрив їх останнім. Режими пінів і ШІМ живуть і після скрипта; після обриву зв'язку модуль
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

Приклади — у `data/lua/` (`bounce`, `heartbeat`, `termdemo`, `c3led`); застосунки (asteroids, craters, climate,
tracker, cat, lc) — пакети в https://github.com/drronnie85/nilka_pkgs (`pkg install asteroids`).
