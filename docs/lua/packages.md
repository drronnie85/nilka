# Lua API: Пакети й робочий стіл

[Зміст](README.md)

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
показують лише їх. Віджети робочого столу з `widgets/` архіву — у `/usr/share/widgets`, статусбару з `statusbar/` — у `/usr/share/statusbar` (див.
[statusbar](screen.md#statusbar)); після встановлення / видалення статусбар перечитує їх сам.

### Бібліотеки, залежності, репозиторії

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
  app/lang/uk.lua         -- переклади (див. app.md, «Переклади»)
  bin/hi.lua              -> /usr/bin/hi.lua (команда оболонки `hi`; лише типове встановлення)
  keyboards/de.lua        -> /usr/share/keyboards/de.lua (розкладка клавіатури)
  lib/hello_util.lua      -> /usr/lib/hello_util.lua (require("hello_util") з будь-якого скрипта)
```

### install.lua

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

### Lua API менеджера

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
