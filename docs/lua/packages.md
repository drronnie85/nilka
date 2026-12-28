# Пакети й робочий стіл

[Зміст](README.md)

Пакет — це zip-архів із застосунком і файлом `install.lua`, що його описує. Найменший:

```
packages/stop/
    install.lua
    app/stop.lua
    app/lang/stop.uk.lua
```

```lua
-- install.lua
return {
    name = "stop", version = "1.0",
    title = {en = "Stop!", uk = "Стоп!"},
    main = "stop.lua",
    desktop = "stop.lua",          -- ярлик на робочому столі
}
```

```
python tools/mkpkg.py packages/stop         # -> build/packages/stop-1.0.zip
```

Скопіюйте архів на пристрій і відкрийте у «Файлах» або `sudo pkg install /sd/stop-1.0.zip`. Щоб його бачили всі —
додайте до [каталогу](https://github.com/drronnie85/nilka_pkgs#додати-або-оновити-пакет).

## Що може бути в архіві

| В архіві | На пристрої | Що це |
|---|---|---|
| `install.lua` | — | опис, обов'язковий |
| `app/` | `/usr/apps/NAME` | застосунок |
| `bin/` | `/usr/bin` | команди: `bin/hi.lua` → `hi` |
| `lib/` | `/usr/lib` | бібліотеки для `require` з будь-якого скрипта |
| `themes/ID/` | `/usr/share/themes` | теми; додайте `kind = "theme"` |
| `keyboards/` | `/usr/share/keyboards` | розкладки; `kind = "keyboard"` |
| `man/МОВА/` | `/usr/share/man` | [довідка](#сторінка-man) команд: `man/uk/hi.md` → `man hi` |
| `settings/РОЗДІЛ/` | `/usr/share/settings` | пункти Параметрів: `NAME.link` (застосунок) або `NAME.lua` (див. нижче) |

Віджети лежать у застосунку (`app/`), а в каталоги їх додають поля `desklets` / `applets` (нижче): ярлик з'являється в
`/usr/share/desklets` або `/usr/share/applets`, і віджет можна вибрати («Додати…» на столі, Параметри → Статусбар).

Мережу, файли, мікрофон та інше чутливе скрипти пакета отримають, лише якщо оголосять його: [`@permission`](app.md#дозволи).
Перелік дозволів людина бачить перед встановленням, а при оновленні — нові серед них.

Пакети ставить лише root, і всі файли в `/usr` лише для читання: свої дані застосунок зберігає в [`fs.data_dir()`](app.md#папка-застосунку-appdata).

## Сторінка man

Пакет із командою (`bin/`) має принести й довідку до неї — `man/МОВА/КОМАНДА.md`, по файлу на команду й мову (`uk`, `en`). Немає сторінки
мовою системи — `man` покаже англійську, далі українську. Самій команді `man` пакет `man` для цього не потрібен.

````
# hi

Привітатися

```
hi [-l] [NAME]
```

- `-l` — голосно

Див. також: `echo`.
````

Перший рядок після заголовка — коротко, що робить команда: його показує `man -k`. Далі — запис команди в ```` ``` ````, параметри
списком, приклади. Зразки — [сторінки вбудованих команд](../man/uk).

## Власний дозвіл

Сервіс знає щось чутливе й віддає це іншим через `service.set_status`? Оголосіть дозвіл у маніфесті його скрипта:

```lua
-- @provides gps "GPS coordinates" icon=gps
```

Після встановлення система знає дозвіл `gps`: показує його в Параметрах і `perm`, а стан сервісу (`service.info`) віддає лише застосункам, яким його дали. Застосунок просить
його як звичайний — `-- @permission gps "Навіщо"`. Без дозволу в `service.info` — `denied = "gps"` замість даних. Скриптам самого пакета дозвіл не потрібен.

Слово `config` наприкінці (`-- @provides gps "GPS coordinates" icon=gps config`) відкриває застосункам з цим дозволом ще й налаштування скрипта
(`sys.app_config`; лише читати): так бібліотека пакета дізнається, на яких пінах приймач, і сама відкриває на них `ext.uart_*` — дозвіл `pins` програмі не потрібен. Є в налаштуваннях ключі чи паролі — не ставте.

Ім'я — малі латинські літери, цифри, `_`; не системне й не зайняте іншим пакетом (інакше пакет не встановиться). Назва перекладається в `lang/`.

## Пункт у Параметрах

Параметри — тека робочого стола `/rom/share/settings`; пакетна `/usr/share/settings` доповнює її (однакові теки — одна).
Розділи — теки з англійськими назвами (на екрані — з їхніх `.name`): `Apps`, `Connections`, `Screen & sound`, `Device`.
Пакет кладе в `settings/РОЗДІЛ/`:

- `NAME.link` — ярлик застосунку: рядок 1 — шлях скрипта, рядок 2 — аргументи; назва й іконка — з `@name` / `@icon`;
- `NAME.lua` — [віджет-рядок](screen.md#віджет-рядок) (`@type desklet`, повертає таблицю):

```lua
-- settings/Device/Control/clicks.lua
-- @type desklet
require "setting"                                  -- помічники: app, admin, onoff, size_text, server, repo_has, info
return {
  icon = "bell", name = _("Clicks"),
  value = function() return onoff(true) end,       -- значення праворуч
  open = function() ui.notify("hi") end,            -- тап: окремим запуском скрипта; значення потім перераховується
  admin = true,                                     -- open — лише після пароля адміністратора
  visible = function() return true end,            -- показувати чи ні
}
```

Службові файли теки (у Параметрах і на столі — однаково):

- `.order` — порядок: імена файлів і папок (`clicks.lua`, `tool.link`, `Тека`) по одному на рядок; решта — за ними.
  Рядок `*` — місце для решти: усе, чого немає в `.order`, стає тут за абеткою (`*` першим — спочатку решта, потім вказане);
  `---` — риска, `--- Network` — підзаголовок між рисками, з перекладом — `--- en=Network | uk=Мережа`. Роздільник, після якого нічого
  не видно, не показується;
- `.name` — назва теки на екрані, рядок на мову: `uk=Моя мережа`, `en=My network`. Береться поточна мова, немає —
  англійська, немає — ім'я папки (словник ОС назв тек не перекладає). У `.order` — завжди ім'я папки;
- `.icon` — іконка теки: назва (`wifi`, як `@icon`) або шлях картинки (сонце для яскравості — `/rom/share/icons/sun.png`).

## install.lua

```lua
-- install.lua працює в пісочниці: без файлів, мережі й require; хуки діють лише через pkg
return {
    name = "hello", version = "1.0",                 -- обов'язкові; name: a-z 0-9 - _ .
    title = { en = "Hello", uk = "Привіт" },          -- рядок або за мовами; так само desc
    desc = "Example package", author = "nilka",
    main = "hello.lua",                              -- головний скрипт (Параметри → Застосунки → Відкрити)
    -- root = { en = "Why", uk = "Навіщо" },          -- лише якщо сервісу справді потрібен root (див. нижче)
    depends = { "other>=1.2" },                      -- >= > = <= <; немає — відмова (pkg install --nodeps)
    requires = { "screen", "uart|ext" },             -- залізо (sys.has); немає — відмова (pkg install -f)
    -- Без install() — типова дія: app/ -> app_dir, desktop -> ярлики, services -> сервіси:
    desktop = "hello.lua",
    desklets = { "card.lua" },                       -- віджети стола (@type desklet) -> ярлики в /usr/share/desklets
    applets = { "applet.lua" },                      -- віджети статусбару (@type applet) -> /usr/share/applets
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
| `pkg.desklet(script [, id])`, `pkg.applet(script [, id])` | ярлик віджета в каталозі `/usr/share/desklets` / `/usr/share/applets`; id — ім'я ярлика (типово: один віджет у полі — назва пакета, інакше `ПАКЕТ-ФАЙЛ`). Ярлик — у списку файлів пакета, прибирається з ним |
| `pkg.desktop(target [, args])` | ярлик у `~/desktop/Apps` того, хто зараз в інтерфейсі (з аргументами запуску). Ярлик уже є десь на столі — вдруге не кладеться; оновлення прибраного не повертає; видалення пакета прибирає ярлики на його файли зі столів усіх користувачів |
| `pkg.service(name, script [, opts])` | сервіс (як `service.add`; той самий name — перезаписується); `opts` (і записи `services`): `args restart desc enabled user screen mic` |
| `pkg.read(name)`, `pkg.exists(name)`, `pkg.files()` | читати архів |
| `pkg.log(...)` | повідомлення (у консоль / лог) |
| `pkg.has("psram")` | чи має пристрій можливість (імена — як у `sys.has`) |

Крім `pkg`, у `install.lua` є звичайні `string`, `table`, `math`, `print` і `statusbar.layout` / `statusbar.set_layout` — поставити свій віджет (на платах без PSRAM `statusbar` там немає — перевіряйте: `if statusbar then`).

**Чого пакету не можна** (встановлення зупиниться, а вже скопійоване прибереться):

- писати кудись, крім своєї `/usr/apps/NAME`, `/usr/bin`, `/usr/lib` і `/usr/share`, чи замінити файл іншого пакета або вбудовану команду;
- зробити ярлик, віджет чи сервіс зі скрипта, якого він сам не поставив, або зайняти ім'я наявного сервісу;
- поставити скрипт, що просить дозвіл, якого немає в жодному скрипті архіву (наприклад, зібраний через `pkg.write`);
- запустити сервіс від root, не сказавши про це.

### Сервіс від root

Сервіси пакета працюють від системного користувача `service` (поле `user` не потрібне, інші імена — помилка) і підлягають дозволам, як і застосунок.
Скрипт сервісу має спільні для пристрою налаштування, `state`, дані й дозволи — [докладніше](service.md#спільні-дані). Якщо цього справді мало, поясніть навіщо полем `root` і вкажіть
`user = "root"` у сервісі:

```lua
root = { en = "Reads the raw flash", uk = "Читає флеш напряму" },
services = { { name = "dump", script = "dump.lua", user = "root" } },
```

Такий сервіс може все, тож пристрій спитає окремо: на екрані й у командному рядку типова відповідь — «ні», а без термінала потрібен
`pkg install --root NAME`. Оновлення пакета, якому вже дозволили, вдруге не питає.

Усе створене цими функціями записується в `/var/lib/pkg/NAME.list` і прибирається при видаленні (папки — лише
створені пакетом і порожні; `app_dir` — цілком). Оновлення: та сама або старіша версія — відмова (`pkg install -f`);
новіша — зупинити сервіси пакета, видалити старі файли, `upgrade()`/`install()`, сервіси, яких більше немає, прибрати.
Дані застосунку (`~/appdata/...` усіх користувачів і `/var/lib/service/appdata/...`) не чіпаються; видалити їх — `pkg purge NAME` або «Видалити також дані?» у Settings.
Файл, який записав і інший встановлений пакет (напр. бібліотеку винесли в окремий пакет), при оновленні й видаленні лишається.

Зібрати пакет на ПК: `python tools/mkpkg.py packages/hello` -> `build/packages/hello-1.0.zip`. Приклад — `packages/hello`.

## Залежності й каталоги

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
      requires = { "screen" }, permissions = { "files", "shell" },   -- що просять скрипти; ще root = "навіщо"
      file = "pkgs/lc-1.1.zip", size = 8726, sha256 = "..." },   -- пакет: BASE .. "/" .. file
} }
```

`pkg update` кладе індекси в `/var/lib/pkg/lists/`; `pkg install NAME` бере найновішу версію з усіх джерел, ставить
залежності, перевіряє розмір, sha256, ім'я й версію. Архів просить більше, ніж сказано в індексі, — без термінала відмова. Свій репозиторій — та сама структура (`tools/build.py` у nilka_pkgs збирає
архіви й індекс), додати — `pkg source add URL`.

## pkg — функції

Ставити й видаляти може лише root. `pkg.dirs()` -> `{apps, bin, lib, themes, desklets, applets, keyboards, settings, man}` — системні папки.

| | |
|---|---|
| `pkg.list() -> {{name, version, title, desc, author, main, app_dir, depends, requires, root}...}` | встановлені; `root` — навіщо сервісам root (якщо просить) |
| `pkg.info(name \| "x.zip") -> {...} \| nil, err` | встановлений пакет / поля архіву; ще `permissions` — `{{name, reason}...}` |
| `pkg.files(name) -> {"f /шлях", "d /папка", "s сервіс"...}` | що належить пакету |
| `pkg.install(zip [, force \| {force, nodeps, root, source}]) -> true \| nil, err` | встановити / оновити (`root = true` — згода на сервіси від root; source — що записати як джерело, напр. URL) |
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
| `desktop.add(target [, args]) -> шлях .link \| nil, err` | ярлик (або віджет) у `~/desktop` — `/home/nilka/desktop` (файл `.link`: 1-й рядок — ціль, 2-й — аргументи) |
| `desktop.remove(target \| ярлик) -> n` | прибрати ярлики на ціль |
| `desktop.list() -> {{file, target, args}...}` | усе на робочому столі |
| `desktop.has(target) -> bool` | |
