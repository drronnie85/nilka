# Lua API nilka

Lua 5.4. Скрипт запускається з файлового менеджера (тап на `.lua`), з консолі (`lua FILE [ARG...]`) або
з REPL (`lua`). `require` шукає в папці скрипта, `/usr/lib` (бібліотеки пакетів), `/rom/lua` (вбудовані в прошивку, напр.
`getopt`), `~/lib` і поточній папці — системні раніше за ті, куди пише звичайний користувач.
Шляхи — «пристроєві»: `/flash/...`, `/sd/...`; відносні — від папки скрипта.

| Файл | Про що |
|---|---|
| [Застосунок](app.md) | цикл кадрів, `state`, папка даних, маніфест і `@config`, переклади, аргументи |
| [Графіка й ввід](graphics.md) | `display`, `image`, `controller`, `transforms`, `geometry` |
| [Діалоги й меню](ui.md) | `ui.alert/ask/input/menu/...`, `ui.Menu`, екрани ОС |
| [Екран: заставка, шпалери, статусбар](screen.md) | `screensaver`, `wallpaper`, `keyboard`, `feedback`, `statusbar` і віджети |
| [Звук](sound.md) | `audio`, `buzzer`, `vibro`, `rtttl`, `sounds`, `btaudio` |
| [Система](system.md) | `sys`, `users`, `prefs`, `fs`, `wifi`, `time`, `battery`, яке є залізо |
| [Мережа](network.md) | `http`, `net`, `httpserver`, `mqtt`, `crypto` |
| [Піни й порти](pins.md) | `serial`, `ext` — GPIO, АЦП, ШІМ, I2C, UART |
| [Консольні програми](console.md) | команди оболонки на Lua, `getopt`, `termui`, `io.read`, `term` |
| [Сервіси](service.md) | `service` — фонові скрипти |
| [Пакети й робочий стіл](packages.md) | `pkg`, `install.lua`, `desktop` — ярлики |
| [Теми й розкладки клавіатури](themes.md) | формат `theme.lua` і файлів розкладок |
| [Сумісність з KeiraOS](keira.md) | імена Lua API KeiraOS |

На пристрої: `man ui.ask`, `man screensaver`, `man -k mqtt` — та сама документація.

## Найкоротший приклад

```lua
function nilka.draw()
    display.clear(0)
    display.text("Привіт!", display.width / 2, display.height / 2, display.rgb(255, 255, 255), 28, "center")
end
```

## Стиль API

Модуль — за темою (`wifi`, `battery`, `time`, `fs`...), а не все в `sys`. Значення — функція `x()`,
запис — `set_x(v)`; прапорець — `enabled()` / `set_enabled(v)`. Чи є залізо — поле `available` модуля (виняток — `serial`:
там `available()` — кількість байтів, як в Arduino, а наявність — `serial.supported`). Окремі значення + `status()` — усе
разом таблицею. Імена — snake_case. Службове (лише для системних застосунків) — з `_`. Сумісність з Keira — свої імена.
