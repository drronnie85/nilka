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
| `statusbar/`, `widgets/` | `/usr/share/statusbar`, `/usr/share/widgets` | [віджети](screen.md#statusbar) |
| `settings/РОЗДІЛ/` | `/usr/share/settings` | пункти Параметрів: `NAME.link` (застосунок) або `NAME.lua` (див. нижче) |

Пакети ставить лише root, і всі файли в `/usr` лише для читання: свої дані застосунок зберігає в [`fs.data_dir()`](app.md#папка-застосунку-appdata).

## Пункт у Параметрах

Параметри — дерево файлів: системне `/rom/share/settings` і пакетне `/usr/share/settings`, однакові теки зливаються.
Розділи: `connections`, `apps`, `look` (Екран і звук), `controls`, `device`, `developer`. Пакет кладе в `settings/РОЗДІЛ/`:

- `NAME.link` — ярлик застосунку: рядок 1 — шлях скрипта, рядок 2 — аргументи; назва й іконка — з `@name` / `@icon`;
- `NAME.lua` — пункт, що повертає таблицю:

```lua
-- settings/controls/clicks.lua
return {
  icon = "bell", name = "Clicks",                 -- як у m:add
  value = function() return "on" end,            -- значення праворуч (оновлюється, коли повертаєшся)
  open = function(m, i) ui.notify("hi") end,      -- дія; true — закрити меню
  admin = true,                                    -- open — лише після пароля адміністратора
  visible = function() return true end,           -- показувати чи ні
}
```

Тека з `.menu` (`return {name = "...", icon = "..."}`) — підменю; `.order` — порядок ключів (ім'я файла без розширення),
решта — за абеткою після них. Шлях у дереві — аргумент Параметрів: `ui.launch("/rom/apps/settings/settings.lua", "device/language")`.

## install.lua

```lua
-- install.lua: поля читаються в пісочниці (без ФС), функції — хуки під час дії
return {
    name = "hello", version = "1.0",                 -- обов'язкові; name: a-z 0-9 - _ .
    title = { en = "Hello", uk = "Привіт" },          -- рядок або за мовами; так само desc
    desc = "Example package", author = "nilka",
    main = "hello.lua",                              -- головний скрипт (Параметри → Застосунки → Відкрити)
    depends = { "other>=1.2" },                      -- >= > = <= <; немає — відмова (pkg install --nodeps)
    requires = { "screen", "uart|ext" },             -- залізо (sys.has); немає — відмова (pkg install -f)
    -- Без install() — типова дія: app/ -> app_dir, desktop -> ярлики, services -> сервіси:
    desktop = "hello.lua",
    folder = "Tools",                                -- тека ярликів на столі (типово "Apps"; Games, Radio, Tools...)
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
| `pkg.desktop(target [, args])` | ярлик на спільному робочому столі, у теці `folder` — `/home/public/desktop/Tools`; бачать усі (з аргументами запуску). Однойменна своя тека й спільна — одна тека; назва перекладається словником ОС |
| `pkg.service(name, script [, opts])` | сервіс (як `service.add`; той самий name — перезаписується); `opts` (і записи `services`): `args restart desc enabled user screen mic` |
| `pkg.read(name)`, `pkg.exists(name)`, `pkg.files()` | читати архів |
| `pkg.log(...)` | повідомлення (у консоль / лог) |

Усе створене цими функціями записується в `/var/lib/pkg/NAME.list` і прибирається при видаленні (папки — лише
створені пакетом і порожні; `app_dir` — цілком). Оновлення: та сама або старіша версія — відмова (`pkg install -f`);
новіша — зупинити сервіси пакета, видалити старі файли, `upgrade()`/`install()`, сервіси, яких більше немає, прибрати.
Дані застосунку (`~/appdata/...` усіх користувачів) не чіпаються; видалити їх — `pkg purge NAME` або «Видалити також дані?» у Settings.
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
      requires = { "screen" },
      file = "pkgs/lc-1.1.zip", size = 8726, sha256 = "..." },   -- пакет: BASE .. "/" .. file
} }
```

`pkg update` кладе індекси в `/var/lib/pkg/lists/`; `pkg install NAME` бере найновішу версію з усіх джерел, ставить
залежності, перевіряє розмір і sha256. Свій репозиторій — та сама структура (`tools/build.py` у nilka_pkgs збирає
архіви й індекс), додати — `pkg source add URL`.

## pkg — функції

Ставити й видаляти може лише root. `pkg.dirs()` -> `{apps, bin, lib, themes, statusbar, widgets, keyboards, settings}` — системні папки.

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
| `desktop.add(target [, args]) -> шлях .link \| nil, err` | ярлик (або віджет) у `~/desktop` — `/home/nilka/desktop` (файл `.link`: 1-й рядок — ціль, 2-й — аргументи) |
| `desktop.remove(target \| ярлик) -> n` | прибрати ярлики на ціль |
| `desktop.list() -> {{file, target, args}...}` | усе на робочому столі |
| `desktop.has(target) -> bool` | |
