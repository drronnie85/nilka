# Ввід: енкодер, тач, кнопки, клавіатури

> Витяг з `CLAUDE.md` -> «Архітектура». Карта всіх тем — [README](README.md). Перехресні
> посилання «вище/нижче» можуть вести в інший файл теми.

- `nilka::input` (`input.h/.cpp`) — уніфікований ввід для Knob і Лілки (ціль: та сама ОС на обох, НЕ порт Keira).
  Плата в `config.h` задає `NILKA_HAS_KEYS/ENCODER/TOUCH` (+ `NILKA_KEY_PINS` для кнопок), `NILKA_DISPLAY_ROUND`.
  Таск 10 мс опитує залізо -> черга `Event`: KeyDown/Up/Repeat, Rotate(delta), TouchDown/Move/Up, Gesture
  (Tap, LongPress, свайпи). Свайпи за зонами (відносно центру, ‰): From{Top,Bottom,Left,Right} — старт у крайовій
  зоні (>550) і рух усередину; To{...} — старт у центрі (<350), кінець у крайовій; TopToBottom/BottomToTop/LeftToRight/RightToLeft — від крайової зони до протилежної; інакше Swipe{Up,...}.
  `swipeDirection()` зводить усе до напрямку. Кожна подія має семантичну `Action`: Next/Prev (Rotate±, стрілки),
  Activate (Tap/A), Back (TopToBottom — повний свайп згори донизу / B), Menu (LongPress/Start). `caps()` — що є на пристрої.
- Ривок енкодером (12.2026; `pollFlick` у input.cpp, будь-який енкодер): праворуч — KeyDown A, ліворуч — B, будь-де в ОС (`e.spin`). Після 500 мс
  тиші весь рух >= 5 кроків за <= 350 мс в один бік, тоді 350 мс тиші; межі — із запису рук користувача. Кроки притримуються, доки не ясно
  (крок одразу — Rotate з delta 0: лише вібро й пробудження; повільний крок — за 70 мс; довгий рух — усе притримане одним Rotate). Гра, що керує
  енкодером, вимикає: `App::spinGestures()`, Lua `nilka.spin_gestures = false` (asteroids, cat), клавіатура (TextInput). Користувач — Параметри -> Система -> Жести кільця (особисте "input"/"spin", `ui::spinGestures()`, Lua `ui.spin_gestures()`).
  На lilka_enc (є кнопка, інший енкодер) межі НЕ перевірено.
- Розкладки клавіатури (`system/keyboard.*`, 12.2026): Lua-файл лише з даними (`system/luadata.*` — спільний завантажувач з темами):
  name, short, rows, ring, upper; ~/.local/share/keyboards > /usr/share/keyboards (пакети: keyboards/, `kind = "keyboard"`) > /rom/share/keyboards
  (en, uk). Особисте "keyboard": off (список вимкнених — нова працює одразу), last. TextInput: кнопка з short перемикає по колу (одна
  розкладка — кнопки немає), masked — з en; дії кнопок сітки — `acts`, не за текстом. Settings -> Система -> Клавіатура. `rows` згодом —
  і для фізичної клавіатури. Перекладу інтерфейсу пакет не додає (рішення користувача).
- Bluetooth-клавіатура (`nilka::blekbd`, 12.2026; `NILKA_HAS_BLEKBD` = є екран): свій HOGP-клієнт на NimBLE (не esp_hidh: падає на assert при
  збоях), розбір звітів — `hidreport.*` (масив і NKRO), клавіші — в `nilka::kbd`. Таск "blekbd" (6 КБ PSRAM), prefs "blekbd": on (типово 0), addr, type,
  name. Пам'ять BLE резервується при старті (`bleInUse()` читає NVS), тому увімк./вимк. — перезапуском. Контролер урізано (`startStack`), пули NimBLE —
  у PSRAM (`-Wl,--wrap=nimble_mem_*` у platformio.ini). Ядро зібране
  з BLE_EXT_ADV: реклама — `BLE_GAP_EVENT_EXT_DISC`. Усе, що пише ключі NimBLE (NVS) з таску, — в os::runInternal. Поза сполученням ключ мусить
  лишитись той самий (`sameKey`), інакше чужий пристрій з адресою клавіатури сполучився б мовчки (Just Works) і друкував: клавіші — лише після
  перевірки (`live`), помилка "pair it again". Відмовляти в записі через ble_hs_cfg.store_write_cb пробували — підміну не спинило.
  BLE-спостерігач (`ble.h`, Lua `ble.*`) — у тому ж blekbd_esp.cpp: `record()` з `onAdvert` пише всі пакети в таблицю (128, PSRAM);
  `ble::observe` — термін, поки слухати (активний пошук без фільтра повторів); таск: при з'єднаній клавіатурі слухає паралельно
  (`serve`), інакше `doObserve` замість перепідключення. sim — вигадані трекери. Пакет `blescan` (nilka_pkgs).
  HID-пристрій (`ble::hid`, Lua `blekeyboard`, 12.2026; Knob + Windows: сполучення з PIN, Caps Lock туди й назад (LED-вихід), media, друк тексту — перевірено) — теж там: GATT-сервіси HID (звіти 1 —
  клавіатура з LED-виходом, 2 — Consumer) і DIS реєструються в `begin` до старту хоста (`hidev::registerServices`, разом з
  ble_svc_gap/gatt — ядро їх само не кличе). Сполучна реклама — на тому ж слоті 0, що й передавач (`hidOn`/`spamming`
  розводять), публічна адреса; з'єднання з комп'ютером має свій колбек GAP (`hidev::onGap`: код — DISP, повторне сполучення
  дозволено, обрив — реклама знову). Звіти шле таск застосунку (`notify`, повтор при ENOMEM); `ble_max_act` = 4. Друк тексту —
  зворотна розкладка `ui::keyboard::find` (settingslua.cpp). `layout "alt"` — Alt+код на цифровій частині (`typeAlt`; Windows, ASCII, Num Lock на час друку). sim: комп'ютер «підключається» за 1.5 с, звіти — у журнал.
  USB-клавіатура (`nilka::usbkbd`, Lua `usbkeyboard`, 12.2026; Knob + Windows: перелік, Caps Lock туди й назад, media, друк (en) — перевірено; кирилиця, BIOS — ні; TinyUSB з BLE — -9 КБ внутрішньої RAM) — у usbdrive_esp.cpp поруч із флешкою:
  спільні `deviceInit`/`deviceRelease`, `usbMode` — флешка або клавіатура до перезапуску. Лінії USB-Serial/JTAG повертає
  `restorePhy`: обробник вимкнення (esp_register_shutdown_handler — будь-який esp_restart; перевірено через sys.reboot) і
  `usbdrive::recover()` першим у `nilka::begin` — лише після падіння/WDT з бітом OTG (не перевірено).
  Інтерфейс HID з boot protocol (кінцеві точки 1, як у Arduino USBHID — для BIOS), той самий опис звітів, що й у BLE;
  колбеки tud_hid_* — свої (бібліотеку USB Arduino не тягнемо). Заглушку hidd у usb_stubs_esp.inc прибрано.
  Lua: транспорт (`Transport` у settingslua.cpp) — upvalue спільних type/key/send/media обох модулів.
  Lua `btkeyboard.*`, UI — `rom/apps/bluetooth`. Перевірено на Knob з клавіатурою-стендом (друга плата): код, неправильний код, забути, перезапуски
  обох, підміна; зі справжньою клавіатурою — НЕ перевірено. `os::LargeAllocator<T>` (PSRAM) — для контейнерів std (рядки `Vt` термінала).
- Екран «Клавіатура для ПК» — `rom/apps/pckeyboard` (12.2026; ярлики в Параметри → Зв'язок і стіл → Програми): друк, клавіші, мультимедіа,
  розкладка ПК (`state.layout`). USB, якщо комп'ютер його прийняв, має перевагу над BLE; BLE — лише поки екран відкрито. Тест — сценарій 31 (sim).
- Фізична клавіатура (12.2026): `nilka::kbd` (kbd.h, lib) — драйвер (sim `--kbd`, згодом BLE / USB) подає коди USB HID (`set`/`report`), таск
  input робить KbdDown/Up/Repeat (`e.kbd.{code,mods}`). `fromKeyboard` в ui.cpp: розкладка -> застосунок (onEvent) -> кнопка (`keyEvent`:
  стрілки, Enter A, Esc B, Tab Select, F1 Start, F2 D, Home C; PrintScreen — знімок). Текст — `ui::keyboard::text(e)` (поля `keys`/`shift` розкладки;
  Win+Space, Alt+Shift, Caps Lock). TextInput ховає екранну клавіатуру, поки друкують. Lua `keyboard.read/connected`, `ui.inject("kbd", code, mods)`;
  сценарій sim: `kbd КОД [МОД]` (hex), `type ТЕКСТ`.
- Розкладка в пам'яті (`keyboard::KeyChars`, 27.12.2026): написи клавіш — один рядок і масив зсувів; рядки екранної сітки в кеші фізичної
  клавіатури не тримаються. Перша натиснута клавіша коштувала 18 КБ, тепер 2.
