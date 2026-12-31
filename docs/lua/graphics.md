# Графіка й ввід

[Зміст](README.md)

Намалювати кадр і дізнатись, що натиснув користувач. Мінімальна програма — кружечок, що їздить за пальцем (Knob) або
стрілками (Лілка):

```lua
local x, y = display.width / 2, display.height / 2

function nilka.update(dt)
    local s = controller.get_state()
    if s.touch.pressed then x, y = s.touch.x, s.touch.y end
    if s.left.pressed then x = x - 100 * dt end
    if s.right.pressed then x = x + 100 * dt end
end

function nilka.draw()
    display.clear(0x101820)
    display.fill_circle(x, y, 20, 0xFFAA00)
end
```

Координати — від лівого верхнього кута; розмір екрана у кожного пристрою свій, тож рахуйте від `display.width` і `display.height`. На круглому
екрані (`display.round`) кути обрізані: безпечний квадрат — близько 70 % ширини. Колір — `0xRRGGBB`.

## display — полотно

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
| `display.release()` | віддати пам'ять кадру до наступного малювання: перед меню чи діалогом поверх полотна (плата без PSRAM — +20-30 КБ, на решті нічого не робить). Далі кадр треба намалювати весь |

Координати — цілі або дробові (відкидається дробова частина). Передається лише змінена область кадру.
На платі без екрана `display.available` — `false`, а функції дають помилку «no screen on this device».

### image — спрайти
- `image.load(path [, transparent]) -> img` — BMP (8/16/24/32), PNG, JPEG baseline; альфа < 128 — прозоро;
  `transparent` — колір, який не малюється.
- `image.rotate(img, degrees [, blank]) -> img` — новий того ж розміру, поворот за годинниковою.
- `img.width`, `img.height`, `img:free()`.

- `display.image_file(path, x, y) -> true | nil, why` — намалювати картинку просто з файлу: для великих і багатьох (мапа, галерея).
  Працює на всіх платах, пам'яттю опікується система: або тримає розгорнуті картинки, або читає з носія лише видимий шматок. `why`:
  `"loading"` — ще не розгорнуто, намалюйте кадр знову (за кадр розгортається одна); `"missing"` — файлу немає; `"damaged"` — не картинка
  чи недописана; `"memory"`, `"read"`. Де PSRAM немає, годяться лише файли від [`http.download`](network.md#http) з полем `image`.

## controller — ввід

`controller.get_state() -> s` — стан з попереднього виклику (опитувати раз на кадр):

- `s.up/down/left/right/a/b/c/d/select/start` = `{pressed, just_pressed, just_released}` (Лілка);
- `s.rotate` — кроки енкодера (+ за годинниковою); різкий поворот — це `a` / `b`, див. [`nilka.spin_gestures`](app.md#вихід-і-системні-жести);
- `s.touch` = `{pressed, just_pressed, just_released, x, y}`;
- `s.gesture` — `"tap"`, `"long_press"`, `"swipe_up"`…, `"from_top"`…, `"to_left"`…, повні від краю до краю `"top_to_bottom"`, `"bottom_to_top"`, `"left_to_right"`, `"right_to_left"` або `nil`;
- `s.swipe` — `"up"`/`"down"`/`"left"`/`"right"` або `nil`;
- `s.next`, `s.prev` — кроки «далі/назад» (енкодер або стрілки), `s.activate`, `s.back`, `s.menu`, `s.home`, `s.settings` — bool (home/settings — лише з `capture_back`).
  Семантика однакова на Knob і Лілці.

`controller.caps() -> {keys, encoder, touch, round, keyboard}`.

Фізична клавіатура (`keyboard.connected() -> bool`) спершу вдає кнопки: стрілки, Enter / пробіл — A, Esc / Backspace — B, Tab — Select,
F1 / Menu — Start, Home — C, F2 — D, а на полотні ще + (=) — C, - — D. Застосунку, якому потрібні самі клавіші, — черга подій:

- `keyboard.read() -> e | nil` — `e.key` (`"a"`, `"1"`, `"/"`, `"enter"`, `"esc"`, `"backspace"`, `"tab"`, `"space"`, `"up"`…, `"pgup"`, `"f1"`…,
  `"shift"`, `"ctrl"`, `"alt"`; за місцем на US-розкладці), `e.text` — символ за поточною розкладкою (`""` — не літера), `e.down` (`false` —
  відпустили), `e["repeat"]`, `e.ctrl/shift/alt`, `e.code` — код USB HID. Відколи скрипт її кличе, клавіші кнопками більше не
  стають — крім Esc (Back), якщо немає `nilka.capture_back`. На Cardputer Esc — клавіша `` ` ``, Fn не потрібен. Потрібне полотно (`display.*`).

## btkeyboard — Bluetooth-клавіатура

Лише сполучення; натискання приходять у `keyboard.read()`, як з будь-якої фізичної клавіатури. Клавіатура — Bluetooth Low Energy, одна.

| | |
|---|---|
| `btkeyboard.available` | чи вміє це пристрій |
| `btkeyboard.enabled() -> bool`, `btkeyboard.set_enabled(bool)` | увімкнути чи вимкнути; діє після перезапуску (`sys.reboot()`). Увімкнена займає близько 30 КБ внутрішньої RAM |
| `btkeyboard.status() -> {state, addr, name, battery, passkey, error, revision}` | `state`: off, restart (чекає перезапуску), idle, scanning, waiting (клавіатура спить), connecting, connected; `passkey` — рядок цифр, які треба набрати на ній; `error` — чому не вийшло; `revision` росте з кожною зміною |
| `btkeyboard.scan()`, `btkeyboard.devices() -> {{addr, name, rssi}, ...}` | пошук, ~8 с |
| `btkeyboard.connect(addr)`, `btkeyboard.forget()` | сполучити, забути |

`set_enabled`, `scan`, `connect`, `forget` — лише root (з екрана — через `ui.require_admin`).

## ble — BLE-спостерігач

Реклама всіх BLE-пристроїв навколо (сканер, детектор трекерів). Той самий стек, що й у клавіатури: працює, лише коли
Bluetooth LE ввімкнено (`ble.enabled()`, те саме, що `btkeyboard.enabled()`) і пристрій після цього перезапущено.

| | |
|---|---|
| `ble.available` | чи вміє це пристрій (`sys.has("ble")`) |
| `ble.running() -> bool` | стек працює |
| `ble.enabled() -> bool`, `ble.set_enabled(bool)` | увімкнути чи вимкнути Bluetooth LE; діє після перезапуску; `set_enabled` — root |
| `ble.observe(seconds) -> bool` | слухати ще стільки секунд (кожен виклик продовжує; 0 — стоп). Кличте періодично, поки застосунок відкритий: закрився — пошук сам спиниться. Поки слухаємо, заснула збережена клавіатура не перепідключається (підключена — працює далі) |
| `ble.observing() -> bool` | зараз слухаємо |
| `ble.adverts([within_s]) -> {{addr, random, rssi, age, since, count, adv, rsp}, ...}` | бачені пристрої (до 128; `within_s` — лише ті, що озивались за стільки секунд). `random` — випадкова адреса; `age` / `since` — мс від останнього / першого пакета; `count` — пакетів; `adv` / `rsp` — сирі AD-структури реклами й відповіді на запит (рядки байтів, до 31): `[довжина][тип][дані]...` |
| `ble.clear()` | забути бачене |
| `ble.advertise(payloads [, interval_s]) -> bool` | передавач для перевірки детектора спаму. `payloads` — список рядків байтів (сирі AD-дані, кожен ≤ 31 байт), шле їх по колу що `interval_s` (мінімум 0.1 с, швидше валить контролер), на кожен пакет — нова випадкова адреса. Порожній список або `nil` — стоп. Реклама несполучна: на справжні телефони спливайок не дає — детектор перевіряти на другому пристрої nilka (поки передаємо, спостерігач тут на паузі). Відбитки (Apple, Fast Pair, Swift Pair, Samsung, iBeacon) формує застосунок, не ядро |
| `ble.advertising() -> bool` | зараз передаємо |

## blekeyboard — nilka як Bluetooth-клавіатура

nilka прикидається BLE-клавіатурою (HID over GATT) для комп'ютера, телефона чи телевізора: друкує текст, натискає
поєднання клавіш і мультимедійні клавіші (гучність, пауза). Той самий стек, що й у `ble`: потрібні `ble.enabled()` і
перезапуск.

Поки ввімкнено (`start`) і ніхто не підключений, nilka рекламується як клавіатура — на комп'ютері її видно в «Додати
Bluetooth-пристрій». Сполучитись може будь-хто поруч, тож вмикайте на час роботи й дивіться `peer`. Комп'ютер з
клавіатурою попросить код — `status().passkey`, його набирають на комп'ютері; телефон сполучається без коду. Сполучені
комп'ютери пам'ятаються (до 3 записів разом зі збереженою Bluetooth-клавіатурою; зайвий витісняє найстаріший) і
підключаються самі, щойно знову `start`. Реклама займає той самий слот, що й `ble.advertise`: разом не працюють.

| | |
|---|---|
| `blekeyboard.available` | чи вміє це пристрій |
| `blekeyboard.start([name]) -> bool` | увімкнути (ім'я в рекламі, типово `nilka`; ще раз — змінити ім'я). Лишається ввімкненою, доки не `stop` — і після закриття застосунку |
| `blekeyboard.stop()` | вимкнути й розірвати з'єднання |
| `blekeyboard.status() -> {state, peer, passkey, num, caps, scroll, revision}` | `state`: off, advertising (чекає комп'ютер), connected (сполучаються), ready (можна друкувати); `peer` — адреса комп'ютера; `passkey` — 6 цифр для комп'ютера (лише під час сполучення); `num`/`caps`/`scroll` — світлодіоди Lock від комп'ютера |
| `blekeyboard.type(text [, layout]) -> typed, missed` | надрукувати текст. `layout` — розкладка, увімкнена на комп'ютері (`en` типово, `uk`, будь-яка з `/rom/share/keyboards` чи пакетів): з неї nilka знає, яку клавішу натиснути для символу. Символи, яких у ній немає, пропускає (`missed`). Блокує, ~16 мс на символ; Caps Lock на комп'ютері враховує сама. `layout = "alt"` — коди Alt+цифри: мова на комп'ютері байдужа, але лише Windows і лише ASCII (решта — `missed`), ~70 мс на символ |
| `blekeyboard.key(spec [, layout]) -> bool` | натиснути й відпустити: `"enter"`, `"ctrl+c"`, `"ctrl+shift+esc"`, `"alt+f4"`, `"gui+r"`, `"ctrl++"`. Модифікатори: ctrl, shift, alt, gui (win, cmd, super), rctrl, rshift, ralt (altgr), rgui. Клавіші: enter, esc, backspace, tab, space, capslock, printscreen, scrolllock, pause, insert, home, pageup, delete, end, pagedown, left, right, up, down, numlock, menu, f1..f24, або символ за розкладкою (`"ctrl+C"` — те саме, що `"ctrl+shift+c"`). Невідома назва — помилка |
| `blekeyboard.key(code [, mods]) -> bool` | те саме кодом USB HID (Keyboard Page) і бітами модифікаторів: 1 ctrl, 2 shift, 4 alt, 8 gui, 0x10.. — праві |
| `blekeyboard.send(mods, {codes}) -> bool` | звіт як є: натиснуті зараз (до 6), тримаються до наступного звіту; `send()` — усе відпустити. Для ігор і утримання |
| `blekeyboard.media(name [, hold]) -> bool` | мультимедійна клавіша: volume_up, volume_down, mute, play_pause (play, pause), next, prev, stop, eject, brightness_up, brightness_down, home, back, search, browser, mail, calculator — або код Consumer Page. Без `hold` — натиснути й відпустити; `true` — лише натиснути, `false` — відпустити |
| `blekeyboard.forget() -> bool` | забути всі сполучені комп'ютери (збережену Bluetooth-клавіатуру — ні) |

Усе, що надсилає, повертає `false`, поки стан не `ready`.

```lua
blekeyboard.start("nilka")
while blekeyboard.status().state ~= "ready" do sys.sleep(200) end
blekeyboard.key("gui+r")
sys.sleep(500)
blekeyboard.type("notepad\n", "alt") -- за будь-якої розкладки (Windows)
sys.sleep(1000)
blekeyboard.type("Привіт з nilka!", "uk") -- на комп'ютері має бути українська розкладка
blekeyboard.media("volume_up")
```

## usbkeyboard — nilka як USB-клавіатура

Готовий екран для обох — «Клавіатура для ПК» (Параметри → Зв'язок або стіл → Програми).

Те саме, але по USB-кабелю: сполучення не треба, працює й у BIOS та на екрані входу. `start()` перемикає USB із
вбудованого послідовного порту на клавіатуру — COM-порт (консоль, `pio device monitor`, прошивка) зникає до перезапуску:
`stop()`, перезапуск з меню чи `sys.reboot()` (перевставити кабель не досить — Knob на батареї не перезапуститься). Разом із USB-флешкою не працює (одне до перезапуску).
`start` і `stop` — лише root (з екрана — через `ui.require_admin`).

| | |
|---|---|
| `usbkeyboard.available` | чи вміє це пристрій (і USB не зайнятий флешкою) |
| `usbkeyboard.start() -> bool` | стати USB-клавіатурою (root) |
| `usbkeyboard.stop()` | повернути USB і перезапуститись (root) |
| `usbkeyboard.status() -> {state, num, caps, scroll, revision}` | `state`: off, waiting (комп'ютер ще не прийняв), ready, suspended (комп'ютер спить — перший звіт його будить і повертає `false`) |
| `usbkeyboard.type`, `key`, `send`, `media` | як у `blekeyboard`. У BIOS (boot protocol) мультимедійні клавіші мовчки ігноруються |

```lua
ui.require_admin(function() usbkeyboard.start() end)
while usbkeyboard.status().state ~= "ready" do sys.sleep(200) end
usbkeyboard.key("ctrl+alt+t")
```

## transforms, geometry

- `transforms.new()` — одинична матриця 2x2; `t:scale(x [, y])`, `t:rotate(deg)` (за годинниковою),
  `t:multiply(o)`, `t:inverse()` — повертають нову; `t:vtransform(x, y) -> x, y`, `t:get()`, `t:set(m)`.
  Малювати: `display.image(img, x, y, t)` (Keira: `display.draw_image_transformed`).
- `geometry.intersect_lines(ax, ay, bx, by, cx, cy, dx, dy)` — чи перетинаються відрізки;
  `geometry.intersect_aabb(ax, ay, aw, ah, bx, by, bw, bh)`, `point_in_rect`, `point_in_circle`, `intersect_circles`.
