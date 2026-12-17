# Lua API: Екран: заставка, шпалери, статусбар

[Зміст](README.md)

## Особисті налаштування екрана

Значення — свої в кожного користувача (простір prefs сеансу); змінювати може root або сам користувач сеансу.

- `feedback.volume()`, `feedback.set_volume(0..100)`, `feedback.vibro()`, `feedback.set_vibro(bool)` — гучність ОС і
  віброклац на ввід;
- `wallpaper.get() -> {mode, fit, color, image, script}`, `wallpaper.set{...}` — змінені поля й одразу перемалювати
  (`image`/`script` вмикають відповідний режим); `wallpaper.modes` (none color image script), `wallpaper.fits`
  (center tile stretch fit fill), `wallpaper.image_exts`; `wallpaper._luma(path) -> 0..255 | nil` (службова) — середня яскравість
  центральної зони картинки (середні 60 %, де меню): застосунок шпалер питає «Ви впевнені?», якщо світла тема на темних
  шпалерах (< 100) чи темна на світлих (> 160).

## screensaver — заставка й вимкнення екрана

Обидва — за часом без вводу, у налаштуваннях сеансу. Будь-який ввід будить і далі не йде; вмикає екран і нове вікно
(тривога, діалог), повідомлення — ні. На Лілці екран не гасне, поки щось звучить.

| Функція | Опис |
|---|---|
| `screensaver.inhibit(bool)` | `true` — не показувати заставку й не гасити екран, поки вікно цього скрипта (полотно, `ui.Menu`, діалог, консоль) верхнє. `false` — дозволити знову. Знімається саме, коли скрипт завершився. Лише для застосунків: у сервісу, віджета, шпалер — помилка |
| `screensaver.get() -> {file, minutes, off, screen, inhibited}` | `file` — "" — немає; `minutes` — до заставки; `off` — до вимкнення екрана (0 — ніколи); `screen` — чи увімкнений зараз; `inhibited` — хто зараз не дає гасити (ім'я скрипта) або nil |
| `screensaver.set{file, minutes, off}` | змінити (файл — `.lua`, як шпалери, або bmp/png/jpg/gif; 1..120 хв) |
| `screensaver.show() -> bool` | показати зараз; false — файлу немає |
| `screensaver.screen_off()` | вимкнути екран зараз |

Полотно саме собою екран не тримає: гра, у яку не грають, згасне. Карта, годинник, монітор — усе, на що дивляться, не
торкаючись, — хай кличе `inhibit`:

```lua
screensaver.inhibit(true)           -- на старті; або лише поки щось відбувається
```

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
