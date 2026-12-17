# Lua API: Графіка й ввід

[Зміст](README.md)

## display — полотно

Без екрана (headless) `display`, `image` і `controller` — таблиці з `available = false` і `width = height = 0`: будь-яка
функція дає помилку «no screen on this device»; діалоги `ui.*` — текстом у термінал (див. [ui](ui.md)). Яскравість — файл `/sys/class/backlight/lcd/brightness` (`io.open`, docs/shell.md).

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

`controller.caps() -> {keys, encoder, touch, round, keyboard}`.

Фізична клавіатура (`keyboard.connected() -> bool`) спершу вдає кнопки: стрілки, Enter / пробіл — A, Esc / Backspace — B, Tab — Select,
F1 / Menu — Start, Home — C, F2 — D. Застосунку, якому потрібні самі клавіші, — черга подій:

- `keyboard.read() -> e | nil` — `e.key` (`"a"`, `"1"`, `"/"`, `"enter"`, `"esc"`, `"backspace"`, `"tab"`, `"space"`, `"up"`…, `"pgup"`, `"f1"`…,
  `"shift"`, `"ctrl"`, `"alt"`; за місцем на US-розкладці), `e.text` — символ за поточною розкладкою (`""` — не літера), `e.down` (`false` —
  відпустили), `e["repeat"]`, `e.ctrl/shift/alt`, `e.code` — код USB HID. Відколи скрипт її кличе, клавіші кнопками більше не
  стають — крім Esc (Back), якщо немає `nilka.capture_back`. Потрібне полотно (`display.*`).

## transforms, geometry

- `transforms.new()` — одинична матриця 2x2; `t:scale(x [, y])`, `t:rotate(deg)` (за годинниковою),
  `t:multiply(o)`, `t:inverse()` — повертають нову; `t:vtransform(x, y) -> x, y`, `t:get()`, `t:set(m)`.
  Малювати: `display.image(img, x, y, t)` (Keira: `display.draw_image_transformed`).
- `geometry.intersect_lines(ax, ay, bx, by, cx, cy, dx, dy)` — чи перетинаються відрізки;
  `geometry.intersect_aabb(ax, ay, aw, ah, bx, by, bw, bh)`, `point_in_rect`, `point_in_circle`, `intersect_circles`.
