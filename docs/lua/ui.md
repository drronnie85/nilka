# Діалоги й меню

[Зміст](README.md)

Готові вікна системи: запитати, вибрати, ввести текст, показати меню. Вони самі підлаштовуються під круглий і прямокутний екран, дотик і кнопки.

```lua
local name = ui.input("Як вас звати?")
if name and ui.ask("Привіт, " .. name, "Зіграємо?") then
    local level = ui.menu("Рівень", {"Легкий", "Складний"})      -- 1, 2 або nil
    ui.notify("Рівень " .. (level or "не вибрано"))
end
```

Програма чекає, поки користувач відповість; «назад» — це `nil`.

## Діалоги

- `ui.alert(title, text)`;
- `ui.ask(title, text [, default_yes = true]) -> true | false | nil` — «Так / Ні»; `default_yes` — який пункт вибрано
  на старті (для небезпечних дій — `false`);
- `ui.menu(title, items [, fn]) -> index | nil`; з `fn` меню не закривається, `fn(i)` викликається на вибір
  (поверне `true` — закрити);
- `ui.input(title [, default [, mode]]) -> text | nil` — `mode`: `"text"` (типово; порожнє поле — з великої літери),
  `"plain"` — без цього (логіни, адреси, імена файлів), `"password"` або `true` — пароль (крапки, розкладка en);
- `ui.console(command)` — виконати команду від root у консолі на весь екран: видно журнал, закрити можна лише після завершення; не чекає (root)
- `ui.pick_file(title [, dir] [, exts]) -> path | nil` — вибір файлу (корінь — home/, sd/, flash/, etc/...); `dir` — поточний вибір: файл
  відкриває свою папку з ним підсвіченим, папка — відкривається, `nil` — тека, де ця програма вибирала минулого разу (спершу — корінь); `exts` —
  `{"png", "jpg"}` або `"png,jpg"`, без — усі файли; `ui.pick_folder(title [, dir]) -> path | nil` — вибір папки. Вибране доступне без
  [дозволу](app.md#дозволи) `files`, до закриття програми;
- `ui.pick_color(title [, rgb = 0x808080]) -> rgb | nil` — вибір кольору (відтінок / насиченість / яскравість), 0xRRGGBB;
- `ui.config([script]) -> changed` — налаштування скрипта з `@config` (див. [Маніфест](app.md#маніфест-і-налаштування); без аргументу — цього);
- `ui.pick_number(title, value [, {min, max, step, unit, help, preview}]) -> number | nil` — число (енкодер / ←→, тап — OK;
  `preview = "brightness"` — яскравість змінюється наживо);
- `ui.view_text(title, text)` — прочитати довгий текст (тап / Back — закрити);
- `ui.require_admin(fn, ...) -> true, результати fn | false` — як pkexec: `fn` виконується від root. Без питань, якщо
  користувач на екрані має sudo (група `sudo` або рядок у `/etc/sudoers`) чи пароль root вводили за останні 5 хв; інакше — пароль root.
  Застосунку (не з `/rom`) — ще й питання «хоче права адміністратора», щоразу;
- `ui.notify(text [, ms [, kind]])` — не блокує; `kind`: `"info"` (звук `notify`), `"error"` (звук `error`), `"silent"`.
  Для довгої роботи дайте великий `ms` (від 30000): таке повідомлення зникне, щойно прийде наступне — підсумок.

### Де з'являються діалоги

- скрипт із правом на екран (`nilka.screen`) — на екрані; сервіс з `screen=yes` — з `[ім'я]` у заголовку (і в `ui.notify`);
- інакше, якщо є термінал (telnet, консоль) — текстом у ньому: `alert` — Enter; `ask` — `[Y/n]` (y/yes/т/так, n/no/н/ні;
  Enter — типова відповідь); `input` — рядок (Enter — `default`; `masked` — без відлуння); `menu` — нумерований список
  (номер; Enter — назад); `pick_number` — число в межах (Enter — поточне); `pick_file/pick_folder` — шлях (відносний — від
  `dir`), перевіряється наявність і розширення; `pick_color` — `#RRGGBB`; `view_text` — друкує; `notify` — у stderr;
  `config` — нумерований список полів; `require_admin` — лише root (інакше — «run with sudo», `false`);
- без екрана і без термінала (сервіс без `screen=yes`, cron, `nohup`) — `nil` і запис у журнал.

## ui.Menu — екрани застосунку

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
  напр. раз на секунду в `on_tick`); `m:set_value(i, v)` — поставити без виклику `fn`; `m:get(i).value` — поточне (таблиця `m:get(i)` лишається за пунктом: можна тримати в ній свої поля);
- `m:separator([text]) -> i` (з текстом — підпис групи між рисками), `m:set(i, {text=, value=, icon=, fn=})`, `m:set_value(i, v)`, `m:set_title(text)`, `m:get(i)`, `m:count()`,
  `m:remove(i)`, `m:clear()`, `m:select(i)`, `m:selected() -> i | nil`, `m:close()`, `m:is_open()`. Пункти можна міняти й до, й під час показу.
- `m:move(i)` — перенесення пункту: він виділений кольорами `move` / `move_text` теми; енкодер / ↑↓ міняють його місцями з сусідом
  (роздільник — теж сусід), тап / A / Back — готово. `m.on_move(m, from, to)` — після кожного кроку (`m.items` уже
  переставлено), `m.on_move_end(m)` — кінець. Зазвичай `m:move` кличуть з `on_menu` (довгий тап / Start).

Системні екрани ОС на Lua лежать у `/rom/apps` (settings — корінь налаштувань, about, bluetooth, extension, packages,
services, sound, statusbar, wallpaper, wifi); запускаються без консолі і починаються з `nilka.need_gui()`
(з оболонки не запускаються). `m.settings = true` — меню є коренем налаштувань (жест «налаштування» повертає до нього).

## Екрани ОС (для системних застосунків)

- `ui.launch(path [, arg...])` — Lua-застосунок без консолі (той самий, поки працює, вдруге не запускається);
- `ui.open(what [, arg]) -> bool` — екран ОС поверх, не чекає: `"files"` path, `"folder_ro"` path (лише перегляд),
  `"volume"` path (властивості тому), `"text"` path, `"usbdrive"`, `"icon"` user (вибір іконки), `"switch_user"`, `"logout"`,
  `"terminal"` [command] — з командою: виконає її від користувача сеансу, ввід звичайний, після завершення будь-що закриває (застосункам з дозволами — без команди);
  `ui.can_open(what) -> bool`;
- `ui.tr(text)` — переклад словником ОС;
- модуль `appconfig` (`/rom/lua`, `require("appconfig")`) — екрани Lua-застосунку за маніфестом, блокують скрипт:
  `edit(script) -> changed` (те саме, що `ui.config`), `menu(script)` (меню «Налаштування | Деталі»), `details(script)` (опис, версія, автор, вимоги, папки),
  `reset_state(script [, title])`, `clear_data(script [, title])` (з підтвердженням), `icon(man)`, `about(man)`;
- `ui.user_icon(name)` — іконка користувача для пункту меню;
- `ui.inject(kind, ...)` (root) — подія вводу, ніби від заліза (тести, віддалене керування): `"rotate", n` (енкодер),
  `"key", name` (натиснути й відпустити: up down left right a b c d select start), `"gesture", name [, x, y]`
  (назви — як у `controller`: `"tap"`, `"long_press"`, `"from_top"`, `"top_to_bottom"`...), `"kbd", code [, mods]` (клавіша фізичної клавіатури, коди USB HID),
  `"touch", x, y` (палець на екрані, доки не викликано без координат; жести — як від справжнього);
- `ui.screen_text() -> string` (root) — написи на екрані, по рядку `x y w h вибрано текст` на кожен (автотести);
- `ui.buffer_lines() -> now, saved` — рядків у буферах рендеру зараз і після перезапуску; `ui.set_buffer_lines(20 | 30 | 40)
  -> bool` (root; діє з перезапуску). Більше — плавніша прокрутка, менше вільної внутрішньої RAM.
- `ui.render_stats() -> frames, avg_ms, max_ms` — кадри LVGL з попереднього виклику (час рендера разом із передачею)
  і скидає лічильники. Замір прокрутки меню: `ui.render_stats() for i=1,12 do ui.inject("rotate", i%2==0 and 1 or -1)
  sys.sleep(500) end print(ui.render_stats())`;
- `ui.brightness() -> %`, `ui.set_brightness(p [, save = true])` — без керованої підсвітки (Лілка) яскравість програмна: темніші пікселі (енергію не економить);
  `ui.rotation() -> 0..3`, `ui.set_rotation(r)`;
- `ui.spin_gestures() -> bool`, `ui.set_spin_gestures(bool)` — різкий поворот енкодера = A / B (Параметри → Пристрій → Керування → Жести кільця);
- `ui.language() -> "en" | "uk"`, `ui.languages() -> {{code, name, short}, ...}`, `ui.set_language(code)` —
  особиста мова сеансу; відкриті екрани перекладаються на місці, скрипт працює далі: свої тексти оновлює сам (`m:set`,
  `m:set_title`), його меню, що лежать нижче верхнього, закриваються.
- `ui.colors() -> {text, text_dim, primary, surface, surface2}` — кольори теми, числа `0xRRGGBB`.
- `ui.theme() -> id`, `ui.themes() -> {{id, name, light, preview, dir}, ...}`, `ui.set_theme(id [, arg...])` — особиста
  тема сеансу (див. [Теми](themes.md#теми)): кольори й шпалери теми; екрани
  перебудовуються, скрипт запускається знову з `arg`. Поки він відкриває свої меню, на екрані лишається старе; нове
  з'являється, коли скрипт уже чекає в останньому з них (або за 4 с).
