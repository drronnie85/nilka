---
name: nilka-pkg-dev
description: Create, build, and install a nilka package (app, library, theme, service, statusbar/desktop widget) in the sibling nilka_pkgs repo. Use when adding or changing a package in ../nilka_pkgs, building the repo index, or installing a package on a device for testing. Covers the package layout, @config manifest, build.py, syntax-checking Lua, and pkg install -f.
---

# Пакети nilka (`../nilka_pkgs`)

Репозиторій пакетів — сусідня папка `../nilka_pkgs` (github drronnie85/nilka_pkgs).

## Структура пакета

```
packages/NAME/
  install.lua           -- метадані + хуки install/upgrade/remove (пісочниця)
  app/NAME.lua          -- застосунок: @name/@desc/@icon/@requires/@config у коментарях зверху
  app/icon.png          -- 48x48 RGBA
  app/lang/uk.lua       -- переклад: ключ = англійський текст
  lib/*.lua             -- -> /usr/lib (require("x") для всіх)
  bin/*.lua             -- -> /usr/bin (команда)
  themes/ keyboards/ statusbar/ widgets/   -- за типом
```

`install.lua` копіює файли хуками: `pkg.copy("app")`, `pkg.copy("lib", pkg.dirs().lib)`,
`pkg.desktop("NAME.lua")`, `pkg.service(...)`. Поля: `name version title{en,uk} desc{en,uk}
requires author main`. `install`/`upgrade` — функції, `remove` — прибирання.

Приклади для копіювання: `packages/recorder` (простий app+desktop), `packages/gps` (app+lib+service+statusbar),
`packages/rf433` (app+lib). Збирання одного пакета вручну — `tools/mkpkg.py DIR`.

## @config (налаштування застосунку)

Коментарі зверху скрипта. Типи: `text password bool select number color pin`. Приклади:

```lua
-- @config freq select "Frequency" default=433.92 options=433.92,315 unit=MHz help="..."
-- @config n number "Repeats" default=5 min=1 max=20
-- @config cs pin "CS" need=out help="..."     -- вибір піна ext; порожнє поле -> типове в коді
```

У скрипті значення — глобальна таблиця `config`. Діалог налаштувань — `ui.config()`.

## @permission (дозволи)

Мережа, файли поза своєю папкою, мікрофон, BLE, піни, оболонка, координати — лише оголошене:
`-- @permission net "Download the map"` (види — `net files wifi mic ble pins shell` і дозволи пакетів, як `gps`; свій — `@provides`, `docs/lua/packages.md`; пояснення перекладається в `lang/uk.lua`).
Без рядка пакет отримає відмову без питання. Сервіси — від системного `service` (`user` не вказувати), їхні config/state/дані/дозволи спільні для пристрою: `/var/lib/service/appdata`; від root — лише з полем `root = {en,uk}` (навіщо) і `user = "root"`. Хуки — у пісочниці, лише `pkg.*` і `statusbar.layout/set_layout`. Сервіс сам не питає: в застосунку перед вмиканням — `nilka.request("net")`.
Докладно — `docs/lua/app.md`, розділ «Дозволи».

## Збірка репозиторію

```powershell
python tools/build.py        # packages/* -> pkgs/NAME-VER.zip + index.lua (відтворювано)
```

`build.py` обходить усі `packages/` сам — новий пакет реєструвати ніде не треба.

## Синтаксис Lua без заліза

Є хостовий `lua.exe` з тих самих джерел (шукати `luahost/.../lua.exe` у scratchpad попередніх сесій,
або зібрати з `.pio/libdeps/knob/lua`). Перевірка:

```powershell
lua.exe -e "assert(loadfile('packages/NAME/app/NAME.lua')); print('ok')"
```

Прелюдію/логіку (без заліза) можна юніт-тестити тим самим lua.exe.

## Встановити на пристрій для тесту

```powershell
scp -O pkgs/NAME-VER.zip nilka@192.168.1.102:/home/nilka/NAME.zip
python ../RoundKnob/tools/devtest/console.py COM5 -c "pkg install -f /home/nilka/NAME.zip"
```

`-f` — перевстановити ту саму версію. Дані застосунку — `fs.data_dir()` (у backup ідуть; cache — ні).
Видалити з даними: `pkg remove --purge NAME`.

## Правила

- Правити Lua-файли лише Edit/Write або python (utf-8) — НЕ PowerShell Get/Set-Content (кракозябри).
- Переклад інтерфейсу українською — у `lang/uk.lua`; тексти в коді — англійські.
- Коміт і пуш — лише коли користувач просить; `../nilka_pkgs` — окремий git-репозиторій.
