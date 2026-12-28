# Статусбар, повідомлення, шпалери, заставка

> Витяг з `CLAUDE.md` -> «Архітектура». Карта всіх тем — [README](README.md). Перехресні
> посилання «вище/нижче» можуть вести в інший файл теми.

- Оверлеї на `lv_layer_top()` (над усіма екранами, переживають анімації): `system/statusbar.*`. Віджет — Lua-застосунок,
  з `@type applet`, що малює себе сам (`rom/share/applets/*.lua`: memory psram fps clock extension wifi bluetooth battery; пакети —
  поле `applets` install.lua -> ярлик у /usr/share/applets; свої — ~/.local/share/applets): `Context::widget` — display.* на прозорому
  ARGB8888 полотні WIDGET_W x WIDGET_H (140 x 18, без застосунку; render() під Lock віддає кадр `setFrame`: обрізати прозорі
  краї по ширині, порівняти зі старим, lv_image у пігулці). Хост — C++ таск "statusbar" (24 КБ PSRAM, від імені сеансу):
  віджети /rom — один спільний lua_State (07-lua.md), решта — кожен свій (`luart::open` + runFile без циклу), кадри веде хост (`luart::frame`: nilka.init/update/draw,
  період з nilka.fps, за замовч. 1); ліміт кадру 3 с (aborted за `busy`, різниця часу — знакова; render чекає ui::Lock — LVGL тримає його весь рендер) — віджет зупиняється, повтор через 30 с. Де стоїть — налаштування
  хоста: особисте "statusbar" left/center/right (id через кому; чого немає — вимкнено, нове з пакета теж), `setLayout` —
  наживо (`layoutSerial`); зміна @config (`luart::configSerial()` у saveConfig) — перезапуск лише того віджета.
  `statusbar::reload()` — новий таск (поколінням `hostGen`; кадри старого ігноруються): вхід (applyPersonal), pkg install/remove.
  Круглий: пігулки на невидимому `srcScr`, знімок -> `bent()` — полярне відображення по дузі r = R-17 (середина на куті,
  верх назовні), ox/oy — точка дуги в картинці; зсув до 1.5° — лише перенос. Бічна група — до LIMIT 1.40 рад, що не
  влізло — з дальнього краю ховається, замість нього «...»; прямокутний — смужка `statusbar::HEIGHT` = 20 зверху
  (AppManager ставить екрану pad_top і зменшує content()), так само «...». Розкладка — раз за цикл LVGL (`relayoutSoon`).
  Settings -> Екран -> Статусбар (`rom/apps/statusbar`): підписи груп (`m:separator(text)`) «Ліворуч / По центру /
  Праворуч / Вимкнено», тап — `appconfig.menu` (Налаштування | Деталі), довгий тап — `m:move` (наживо). Індикатори — `rom/lua/indicators.lua`.
  `App::setWallpaper(false)` у конструкторі — без шпалер під екраном (Lua-полотно: інакше Lua-шпалери рендерились би й під грою).
  `App::setFullscreen(true)` у конструкторі — без статусбару (dial; Lua — `nilka.fullscreen = true`). За замовчуванням: ліворуч пам'ять
  (число), PSRAM і FPS вимкнено; центр годинник; праворуч розширення, WiFi, BT, батарея (значок). Поки pushFrame передає кадр (`direct`), LVGL-таск не викликає
  lv_timer_handler — інакше рендерив би в ті самі буфери (артефакти, коли статусбар видно). Віджети застосунків `statusbar::add/setText/remove`,
  Lua `statusbar.add(text, align)` -> w:set/w:remove (__gc). USB — батарейка з блискавкою. FPS (за замовч. off) — max(кадри LVGL, кадри pushFrame) за секунду (`ui::frameCounters`). pushFrame передає напряму область кадру мінус
  `statusbar::covered()` (круглий — рамки повернутих віджетів, прямокутний — смужка), під віджетами — лише якщо пікселі там змінились
  (хеш пікселів під кожним віджетом; копії пікселів не тримати — це внутрішня RAM) — інвалідує і одразу lv_refr_now (складає LVGL; тому стек "lua push" 16 КБ; з -O2 LVGL 10 замало); зсув кадру — з координат canvas. `system/notify.*` — `ui::notify(text, ms)`
  з будь-якого таску: пігулка знизу, черга; Lua `ui.notify(text [, ms])`. pushFrame змішує пігулку в кадр сам
  (знімок, див. шпалери нижче). Сервіс network при підключенні: `timesync::start()` + notify.
- Статусбар: під кожним віджетом на круглому — напівпрозора пігулка (`backdrop()`); PSRAM — окремий віджет psram.
- GIF-шпалери — як Lua-шпалери: свій таск "wallpaper" декодує gifdec LVGL (`gd_*`) у два буфери RGB565_SWAPPED і віддає
  `luaFrame()` -> `ui::pushWallpaper`; під час анімацій меню/переходів кадри стоять (див. вище).
- `system/wallpaper.*` — шпалери під УСІМА звичайними екранами: ОДИН lv_image на lv_layer_bottom (+ колір шару), звичайні
  екрани (AppManager::create -> `wallpaper::attach`) прозорі; поки шпалери є, AppManager міняє OVER/OUT-анімації на MOVE
  (меню не накладаються, шпалери малюються раз на кадр — раніше по картинці на кожен екран лагало). Пігулок під пунктами
  меню більше немає (setBackdrops прибрано) — читабельність дає тема (`system/theme.*`). Тема — папка з theme.lua (лише
  дані: load у порожньому _ENV, хук кроків; name, base dark|light, colors{primary secondary text text_dim surface surface2 move move_text},
  highlight true|false, wallpaper{file fit | script | color}, preview) + файли; пошук ~/.local/share/themes > /usr/share/themes (пакети: themes/
  архіву, `pkg::themesDir`, `kind = "theme"` в install.lua -> index.lua -> 7-ма колонка `pkg avail`) > /rom/share/themes
  (dark, light). Особисте "ui"/"theme" = id; `theme::load` при вході — лише кольори (lv_theme_default + `theme::text/textDim/
  surface/surface2` у Menu, Title, ask, textinput, numberinput); `theme::set` — ще й шпалери теми (тема замінює шпалери).
  Lua `ui.theme/themes/set_theme` (rebuild + relaunch, як мова); Settings -> Екран -> Тема (мініатюри, «Ще теми» — лише коли `pkg avail` має невстановлені ->
  packages.lua themes). Статусбар і notify — темні пігулки в будь-якій темі. Пакети тем — theme-starwars, theme-it, theme-matrix (nilka_pkgs; Lua-шпалери).
  Вибраний пункт меню — однаково на обох екранах (`Menu::setTone`): `highlight` теми — підкладка primary (текст чорний, якщо
  акцент світлий; круглий — нерухомий об'єкт `hl` у центрі, ширина переходить між пунктами), false — текст primary; перенесення —
  `move`/`move_text` (типово secondary і контрастний). Решта й заголовок — без підкладок. Карусель: центри пунктів у px (`calcCenters`), риска 10 px, підпис групи 0.6 пункту.
- Заставка бездіяльності (`system/screensaver.*`, не плутати зі splash): порожній прозорий fullscreen `SaverApp` + `wallpaper::setOverride(file)`
  (.lua / картинка / GIF на весь екран, `Context::wallpaperFull`); той самий Lua, що й шпалери, на круглому не перезапускається. Особисте
  "screensaver" file/minutes; `theme::set` ставить `screensaver = {file, minutes}` теми або прибирає. `onInput` у dispatchInput ковтає ввід, що розбудив.
  Не вмикається (і екран не гасне), поки верхній застосунок просить — `App::setKeepAwake(shared_ptr<ui::KeepAwake>)`: Lua
  `screensaver.inhibit(bool)` (один на скрипт — усі його вікна, `Context::keepAwake`; сервісам — помилка), MadPlayer під час відео;
  полотно саме не блокує — або USB-накопичувача. Накрили застосунком — закривається через
  600 мс (видалити екран під час анімації переходу — зависання LVGL). Settings -> Екран -> Заставка (`rom/share/settings/Screen & sound/Screensaver`), Lua `screensaver.*`.

- Вимкнення екрана (12.2026): особисте "screensaver"/"off" (хв, 0 — ніколи, типово 5; заставка — 2) -> `ui::setScreenPower` (screensaver.cpp `tickOff`):
  flushCb/pushFrame відкидають кадри, luaFrame чекає; будить ввід (ковтається), новий застосунок (`AppManager::open`), повідомлення — ні.
  `Display::setPower`: Knob — підсвітка 0 + DISPOFF; Лілка — GPIO46 = 0 (екран, підсвітка і звук), після ввімкнення — `panelInit()`
  заново; `NILKA_POWER_AUDIO` — поки щось звучить, не вимикати. Lua `screensaver.get().off/screen`, `.screen_off()`; Settings -> Екран -> Гасити екран.

- «Будити рухом» (12.2026, лише з `NILKA_HAS_IMU`): особисте "screensaver"/"motion" (типово ні), Параметри → Екран і звук. Поки екран погашено,
  `imu::watch(true)` тримає акселерометр в економному режимі з перериванням any-motion, `tick` питає `imu::moved()`. Датчик не лишається
  увімкненим, коли екран світить. Рукою на пристрої не перевірено.

- Заставка (`system/splash.*`): `/flash/boot.gif` (data/boot.gif — своя, `tools/gen_boot.py`: періодична таблиця -> плитка [Ni]lka, 240x240; більшою за 1:1 не робиться; `splash::wait` — рівно один цикл, не менше 1 с) на чорному екрані від ui::begin до робочого столу
  (statusbar схований; hide — lv_obj_delete_delayed 600 мс).
  NILKA_LITE: та сама анімація (середина кадру, 240x135) — у прошивці, `src/system/boot_lite.bin` (133 КБ, `board_build.embed_files`, пише той
  самий `gen_boot.py`): палітра 128 кольорів, один потік deflate з вікном 4 КБ; таск "splash" розпаковує його (`gz::inflate`) і віддає
  смугами просто в буфер передачі (`ui::pushRows`) — без повного кадру в пам'яті. Екран повернуто боком — без логотипа.
- Довге повідомлення (від 30 с, `PROGRESS_MS` у notify.cpp) — перебіг («Створюється копія…»): наступне замінює його одразу, а не чекає.
