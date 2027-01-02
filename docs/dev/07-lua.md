# Lua: рантайм, полотно, прелюдія, модулі

> Витяг з `CLAUDE.md` -> «Архітектура». Карта всіх тем — [README](README.md). Перехресні
> посилання «вище/нижче» можуть вести в інший файл теми.

- **Модулі за потребою** (`lazy.cpp`, 12.2026): `open()` створює лише мову й стандартне; решту — `_G.__index` на C за першим зверненням
  до імені. Модуль — рядок `{name, open, closes}` у масиві свого файлу (`CORE_MODULES`, `DISPLAY_MODULES`, `NET_MODULES`...);
  `closes` — при закритті стану (net, serial, ext) уже не створювати. Після opener: `protectModule` (root, ROOT_RULES) і
  `guardModule` (дозволи, GUARDS), лише тоді ім'я з'являється в `_G`. `lazyFields` — те саме для полів таблиці (ui.Menu,
  io.stdout, service.*). `pairs(_G)` і чужа метатаблиця на `_G` створюють усе.
  Безпека: opener виконується, коли скрипт уже працює, тому не читає й не кличе нічого, що скрипт міг підмінити (глобальні — закрите
  оточення, поля інших модулів — лише rawget). Новий модуль: opener + рядок у масиві; перевірка — `tests/regress/cases/26_lua_modules.py`.
  Knob: порожній стан 103 -> 28 КБ (з ui 41, з усіма модулями 86; далі ще менше — нижче), запуск `lua -e` 272 -> 64 мс.
- **Збирач сміття** (12.2026, `setup` у runtime.cpp): `generational`; перехід наприкінці `setup` заразом прибирає ~9 КБ сміття від створення
  стану. Синтетичний тест на Knob (44 КБ живих, 12000 дрібних таблиць): пік 93 -> 56 КБ, 1901 -> 1610 мс; `pause` 110 — 57 КБ, але 2722 мс. У спокої
  вільної пам'яті стільки ж. `luart::tidy(L)` (лише `NILKA_LITE`): вільно < 40 КБ — повне прибирання, раз на 300 мс (хук, `menu_open`, `service.all`).
- **Вбудований Lua-код** (12.2026, збірка 530): порожній стан на Knob 32 -> 16 КБ, `ui` +15 -> +12, `display` +5 -> +1, `geometry` +3 -> +2,
  `state` +5 (лише коли скрипт його має), запуск `lua -e` ~20 мс. Вільна RAM у спокої та сама (стани — у PSRAM). Код екрана /rom — 3-9 КБ (appconfig 22).
  Службове розрізано на PARTS (runtime.cpp): `STATE_LUA`, `LOOP_LUA`, `WIDGET_LUA` — кожна вантажиться з першим викликом (`pushPart`); без
  init/update/draw і не сервіс — цикл не потрібен (`needsLoop`). `nilka`, `service`, `need_gui` і захист load/dofile/require/io.input (`harden`) — на C++.
  Новий вбудований код — `loadBuiltin` (замість luaL_loadbuffer): без зневаджувальних даних (`stripTop`), тож у його помилках немає рядків. У `NILKA_LITE`
  так само й головні скрипти /rom. Чужі скрипти — лише текст (`"t"`). Перевірки — `tests/regress/cases/26_lua_modules.py`.
- **Спільний стан віджетів** (`Widget::Pool`, widget.cpp): віджети й рядки з `/rom/share` одного хоста (статусбар; стіл; тека Параметрів)
  живуть в одному lua_State: у кожного своє _ENV (`nilka`, `config`, `_`, глобальні), полотно display підміняється на час виклику.
  Віджети пакетів і користувача — кожен у власному стані (дозволи, помилки, зависання не чіпають решти). `ps`: `lua (statusbar)`, `lua (widgets)`.
  Knob (507 -> 509, після перезапуску): станів 9 -> 3, вільна PSRAM 6811 -> 7059 КБ, RAM 103 -> 107; тека «Екран і звук» — 6175 -> 6827 і 87 -> 95.
- ha (пакет) — пульт Home Assistant по HTTP: вхід логіном і паролем через `/auth/login_flow`, зберігається лише refresh token; стани — `/api/template` готовим
  текстом (увесь `/api/states` у пам'ять не влізе), дії — `/api/services`. `supported_features` у HA — IntFlag (ітерований): у шаблоні — `|int(0)`. Тест — 45_ha.
- Lua 5.4 (`mischief/lua @0.1.1`, MIT; у sim — бібліотека з `.pio/libdeps/knob/lua`, з `-DARDUINO_ARCH_ESP32` лише для неї,
  бо файловий I/O там під цим макросом). `src/system/lua/runtime.*` — `luart::open(Context{out, aborted, cwd})`, хук
  одноразовий: таск "lua watch" (2 КБ PSRAM, prio 5) раз на 100 мс взводить його всім станам (yield 1 мс + переривання;
  постійний хук LUA_MASKCOUNT робив Lua 5.4 вдвічі повільнішою), print/io.write -> `shell::Output`, os.exit, шляхи пристрою
  в io.open/io.lines/dofile/loadfile/os.remove/os.rename (io.open/io.lines — і віртуальні /proc, /dev/null: fs::virtualOpen -> luaL_Stream), package.path — див. нижче.
  `modules.cpp`: sys (millis sleep log version board info reboot; `sys.log(...)` — у Serial), fs (list exists is_dir size mkdir remove rename path cwd),
  wifi (state ip ssid rssi), ui (alert/menu/input — блокують скрипт; відкривають App, чекають `App::setOnClose`).
  `display.cpp`: полотно — перший виклик display.* відкриває CanvasApp; два буфери кадру в PSRAM (`os::allocFrame`,
  вирівняно на 64) у форматі LV_COLOR_FORMAT_RGB565_SWAPPED (порядок байт панелі; потрібен LVGL >= 9.3): задній —
  ціль малювання (прихований lv_canvas), передній — видимий lv_canvas для LVGL при анімації/перекриттях. Малювання через
  lv_canvas_init_layer + lv_draw_* під Lock, pixel/clear — напряму в буфер (значення переставлені). render() чекає
  попередню передачу, МІНЯЄ буфери місцями (лише data-вказівники в lv_draw_buf_t, без invalidate; задній стає stale —
  перша операція не-clear копіює останній кадр) і віддає таску "lua push" (core 1 — разом з LVGL і ISR SPI; з core 0 був panic у spi_bus_lock_bg_exit:
  нова передача стартувала, поки ISR попередньої ще не вийшов; prio 2; скрипт "lua" — core 0) — тепер це гарантує драйвер: Display::drawBitmap/writeCmd через `lcdcore::run`
  (lib/nilka/src/lcd_core*: з іншого ядра — помічник "lcd", 3 КБ внутр., prio 10, на ядрі дисплея; так падали кадри
  шпалер з таску "wallpaper" на core 0 і lv_refr_now знімків з тасків оболонки — IDLE1, spi_bus_lock_bg_exit) -> `ui::pushFrame`: Lock лише
  на старті (flushCb LVGL чекає, поки йде передача), кадр шматками по 20 рядків (BUF_LINES) memcpy у буфери LVGL (внутрішня DMA-RAM,
  подвійна буферизація; без перестановки байт — кадр уже swapped). DMA прямо з PSRAM (`psram_dma_direct`) ПРОБУВАЛИ:
  "E spi_master: DMA TX underflow" — PSRAM не встигає за QSPI, шина ламається. Не повертатись.
  Max transfer — 40 рядків (межа GPSPI ~32 КБ); буфери LVGL — 20 рядків (економія внутрішньої RAM). pushFrame — тайм-аут 500 мс.
  Дельта: кожен буфер пам'ятає фон (останній clear) і рамку «чорнила» (усе поверх фону, з запасом 2 px); clear тим
  самим кольором стирає лише чорнило, лінива копія — лише чорнило обох буферів, render передає join(чорнило кадру,
  чорнило показаного) — `ui::pushFrame(scr, px, area)`. Інший фон / невдала передача (forceFull) — повний кадр.
  Кадр без змін не передається.
  З дельтою (bounce): fps=30 -> 30 d13 r2 p7-9; fps=60 -> 48-52 d17-20 r2 p13.
  show_fps: fps, u/d/r — update/draw/render, p — передача (мс). Вузьке місце — пропускна здатність PSRAM (кадр 260 КБ):
  синхронно 23 fps d23 r20; асинхронно з memcpy 23 fps d20 r22 p29 (таски заважали один одному через PSRAM).
  З обміном буферів: 30 fps (стеля nilka.fps) d16 r2 p22; з fps=60: 33 fps d20 r10 p30 (знову ділять PSRAM).
  RGB565_SWAPPED + memcpy (без swap): fps=30 -> 30 d15 r2 p17; fps=60 -> 39 d23 r2 p20. Тепер межа — малювання (d). API: width/height/round, rgb, clear, pixel, line, rect/fill_rect, circle/fill_circle, arc, text
  (size 14/20/28/48, align), text_size, render. Back закриває полотно -> `Context::killed` (тихе завершення);
  кінець скрипта закриває полотно (__gc). Полотно за замовчуванням — звичайний App (статусбар видно; на прямокутному
  display.height = h-20), `nilka.fullscreen = true` до першого display.* — на весь екран. Закрили полотно (Back/свайп) —
  консоль luarunner теж закривається (назад у файловий менеджер).
  Спрайти (display.cpp): `image.load(path [, transparent])` — BMP 8/16/24/32 біт (bitfields, альфа<128 — прозоро),
  у PSRAM, формат буфера; `image.rotate(img, deg [, blank])`, `img.width/height`, `img:free()`, `display.image(img, x, y)` —
  пряма копія в задній буфер із прозорим кольором. Координати всіх display.* — цілі або дробові (floor).
  `keira.cpp` — сумісність з Lua API KeiraOS (свої реалізації імен): lilka = nilka, display.color565/fill_screen/
  queue_draw/draw_*/print з курсором, resources.load_image/rotate_image/delete, util.time/exit/…, math.clamp/norm/dist/
  rotate/…, buzzer/audio — заглушки. climate (пакет у nilka_pkgs) — кондиціонери HA через MQTT (fullscreen; брокер — @config host/port/user/pass,
  іконка icon.png; стан
  `nilka/climate/<id>/state` retain рядками key=value, команди `.../set/hvac_mode|temperature|fan_mode` з затримкою 700 мс,
  `nilka/climate/refresh`; міст у HA — автоматизація `ha_automation.yaml`; у HA користувача: climate.livingroom_ac,
  climate.bedroom_ac — SmartIR/Broadlink, Mosquitto). Гра asteroids (пакет; Keira, автор and3rson) — майже без змін + керування Knob
  (енкодер — поворот, тап — постріл/старт, утримання — тяга). craters (пакет) — карта OSM (кеш тайлів —
  fs.cache_dir()/tiles) + вибух за тапом, воронки в state {lat, lon, r у метрах}; capture_back (C/D — масштаб). luarunner закриває консоль після скрипта з полотном.
  `controller` (теж у display.cpp, бо події отримує CanvasApp::onEvent -> InputState під ui::Lock): лише опитування, як у
  Keira — get_state() (відкриває полотно) -> up..start {pressed, just_pressed, just_released} з попереднього виклику,
  rotate, touch {.., x, y}, gesture ("tap", "from_top"...), swipe (напрямок), next/prev (кроки, числа),
  activate/back/menu (bool); caps(). Back закриває полотно, якщо не `nilka.capture_back = true` (читається в get_state/render;
  тоді гра виходить сама).
  Прелюдія на Lua (PARTS у runtime.cpp): `nilka.init/update(dt)/draw` — якщо визначені, після основного коду цикл кадрів
  (`nilka.fps` = 30; лічильник FPS — у статусбарі, `show_fps` прибрано), після draw — display.render(); `state` — з `<скрипт>.state` (Lua-таблиця
  "return {...}"; немає файлу — nil, як у Keira), зберігається при виході (навіть після помилки, без хука), `state.save([path])/load([path])/reset()` через метатаблицю.
  Перевірка прелюдії без симулятора: хостовий lua.exe з тих самих джерел (CMake, lua.c).
  Скрипти НЕ в LVGL-таску. Помилки Lua — longjmp: C++-об'єкти в обгортках лише в блоках без викликів, що кидають.
  Shell: `lua` (REPL через `Shell::mode`), `lua -e CODE`, `lua FILE ARGS`; ^C у telnet — `Shell::interrupted` (підгляд у сокет),
  ^D — вийти з REPL; стек telnet 24 КБ. `apps/luarunner` — консоль (таск 24 КБ, Back перериває); файловий менеджер
  запускає `.lua` тапом (і «Run» у деталях). Демо-скрипти — `examples/lua/` (не на пристрої: скопіювати scp у /flash/lua чи ~). `data/` — лише boot.gif ->
  /flash: `pio run -e knob -t uploadfs` (`board_build.filesystem = littlefs`; перезаписує весь розділ), sim/run.ps1 копіює
  `data/` у `nilka_fs/flash` і запускає симулятор з кореня репозиторію.
- Продуктивність Lua-графіки (Knob): примітиви прямі (лінія ~28 мкс, rect/pixel ~5-9 мкс); `canvas()` не бере ui::Lock
  (`closed` атомарний — LVGL тримає Lock на весь рендер). pushCopy копіює шматки на всю ширину `os::dmaCopy` (async memcpy
  GDMA + cache msync; sim — false -> memcpy). waitPending чекає `os::Signal` з колбека DMA (не sleepMs(1): шматок ~0.6 мс,
  сон 1-2 мс — повний кадр був ~40 мс, став ~20). Круглий статусбар: віджети живуть на невидимому екрані `srcScr`, на
  root — `lv_image` з готовою повернутою картинкою (lv_snapshot без повороту + свій білінійний поворот у цілих 16.16; перезйомка
  лише віджета, що змінився — `changed(o)` кладе його в `dirty`; setLabel/setShown/кольори/смужки порівнюють старе значення;
  зсув по дузі до 1.5° — лише переносить картинку). Схований статусбар (fullscreen) не перезнімає. Поки йдуть кадри pushFrame з
  накладкою (`ui::overlayStreaming()`), relayout робиться з `lv_display_enable_invalidation(false)` + lv_obj_update_layout(root)
  (інакше LVGL ~35-50 мс перемальовував полотно з PSRAM під статусбаром щосекунди — «підвисання»), а pushFrame сам передає
  смугу старої+нової рамки накладки (`ovBox`). Знімок віджета під навантаженням ~2-5 мс, поворот ~3-5 мс. pushFrame на круглому не ріже кадр навколо
  віджетів і не кличе lv_refr_now: `statusbar::pieces()` -> відрізки ARGB (ovRuns), pushCopy змішує їх у шматок сам.
  (lv_snapshot кореня з ARGB-картинками на прозорий шар у LVGL 9.3 змішує кольори неправильно — тому pieces.)
  wallpaper.lua напряму: 11.7 -> ~22.5 к/с (fullscreen ~24; межа — draw: повне стирання + PSRAM). Під telnet Lua (таск без
  прив'язки до ядра) може ділити ядро 1 з передачею. Шпалери Lua: render інвалідовує лише змінене (чорнило кадру +
  показаного, `Context::wallpaper(buf, area)`, хук викликається БЕЗ Lock). Поки звичайний екран нерухомий — `ui::pushWallpaper`:
  кадр шпалер напряму (pushFrameImpl, withScreen) + накладка екрана (меню): `buildScreenOverlay` малює екран у ARGB8888 сам
  (`renderArea`: lv_layer + lv_obj_redraw, як lv_snapshot, але лише область `scrDirty` — що змінилось; решта рядків — зі старого
  знімка; один прохід на прозоре — для меню збігається зі знімками на чорному/білому тлі до ±3) -> колір × альфа -> scrRuns по
  рядках (scrRowStart), `blendScreen` у pushCopy перед статусбаром. Змінився екран — подія LV_EVENT_INVALIDATE_AREA
  дисплея (крім `ui::OwnInvalidation` — кадр шпалер, finish_layer прихованого canvas, домальовування під віджетами; крім смужки
  статусбару на прямокутному; крім проби LVGL get_max_row — область x1=x2=y1=0 у КОЖНОМУ рендері) -> назад до LVGL, поки
  не постоїть 100 мс; повна перезйомка ~140 мс. Зорі під меню: 5.2 -> ~22 к/с. Під Lua/GIF-шпалерами анімації є, але поки
  крутиться карусель (`Menu::animating()` — лічильник анімацій, deleted_cb) або йде перехід екранів (prev_scr/scr_to_load дисплея),
  luaFrame кадр не бере (скрипт/GIF чекає): інакше кожен кадр шпалер — повне складання екрана LVGL, 2 кадри на анімацію замість 4
  (~90-100 мс/кадр; раніше анімації під ними вимикали зовсім). Повідомлення (notify) над прямими кадрами (pushFrame і pushWallpaper): знімок пігулки (`notifyPill(serial)`)
  змішується в pushCopy там, де вона зараз; рух/поява/зникнення — у `ui::QuietOverlayChange` (поки йдуть прямі кадри — без
  інвалідації, смугу «було/стало» передає наступний кадр; припинились — `stopStreaming` інвалідує, де пігулку малювали ми).
- Lua display: `fill_rect/rect(..., radius, opa)`, `arc(..., width, opa, rounded)`, `text_arc(str, cx, cy, r, angle, color, size)` —
  літери через `lv_draw_letter` з rotation (піввисоти великої літери — зсув базової лінії, щоб рядок був по центру r).

- Маніфест Lua (`system/lua/manifest.*`, без Lua): коментарі `-- @name/@desc/@author/@version/@icon/@config` на початку
  скрипта; `@config KEY TYPE "Назва" default= help= options= min= max= step= unit= maxlen=` (text password bool select
  number color pin; `select from=файл.lua` — варіанти з файлу даних, до двох рівнів, читає appconfig.lua). Значення — `luart::dataPath(script, ".config")` = ~/appdata/<шлях без розширення>/config (key=value; state —
  `.../state`; `luart::appDir` — застосунок-папка "x/x.lua" -> ".../x"; ~ — `users::dataHome()` (root -> nilka; `appDir(script, create, homeDir)` — чужа, для purge); без /home — /flash/appdata/<ім'я>; `data/` — `fs.data_dir()`),
  у Lua — глобальна `config` (`setConfig` у runFile), `ui.config()` -> `rom/lua/appconfig.lua` (поля через sys.manifest().fields,
  sys.app_config/set_app_config; довгий тап — help, «Скинути все»; потім `sys.reload_config` перечитує config). C++ (Files, робочий
  стіл) — `LuaRunnerApp::appInfo(what, script)` -> `rom/apps/appinfo` (settings/details/reset/clear); `luart::iconFor`. Діалог числа — `system/dialogs/numberinput.*` (`ui::pickNumber`).
  Іконка: `Menu::add(icon)` — символ або шлях картинки (починається з '/'): `system/icons.*` `ui::iconImage(path, size)` —
  зменшена під висоту шрифту пункту ARGB8888, кеш (ключ — шлях+розмір+розмір файлу); сусіди каруселі — image_opa.
  `MenuApp` копіює рядок іконки. Files і файлпікер — ім'я файлу і значок типу (`FileManagerApp::typeIcon`); деталі .lua —
  aboutRows + «Налаштування». Робочий стіл (запускач) — назва з @name та @icon (`iconOf`), довгий тап по .lua — MenuApp
  (про застосунок, Налаштування, Прибрати).
- Lua `service` (Keira): name, interval (замість fps у циклі прелюдії), list() (`luart::setServiceList`, дає autorun).
  `state = state or {}` — метатаблиця _G.__newindex чіпляє save/load/reset до нової таблиці.
- Lua `netlua.cpp`: net (fd + тайм-аути в реєстрі, закриваються в __gc), mqtt (власний 3.1.1, QoS 0-2 без повторів, черга 64),
  crypto (Keira: hex(IV+AES-CBC PKCS7)); на Lua (рядок NETLUA): httpserver, transforms (a b c d), geometry. `display.image(img, x, y, t)` —
  зворотне відображення по рамці, опора — (x, y); Keira `draw_image_transformed`. Тест mqtt — локальний брокер на python (без зовнішніх).
- Переклади Lua (`system/lua/lang.*`): ключ — англійський текст; `lang/<скрипт>.<мова>.lua` або `lang/<мова>.lua` поруч зі
  скриптом (мова "en"/"uk" = `ui::language()`; `languageShort` — "ua", але файли — uk), читається окремим порожнім станом Lua
  (лише дані), кеш шлях+розмір. `_(s, ...)` — C-замикання з таблицею (format при аргументах), `nilka.lang`. `readManifest`
  перекладає name/desc/label/help/unit і `optionLabels` (options — значення). У скриптах `for _, v` затіняє `_` -> `_i`.
  Перекладено: asteroids, cat, climate, craters, tracker, lc (маніфести й тексти — англійською).
- Аргументи: `luart::splitArgs/splitCommand/joinArgs` (лапки; рядок-наявний-файл — шлях з пробілами). `.link`: рядок 1 — ціль,
  рядок 2 — аргументи (`fs::readLinkArgs`, `makeLink(dir, target, args)`); Files -> LuaRunnerApp(path, args).
  Сервіс: `exec=скрипт арг...` (Unit::args), `svc::add(..., AddOptions{args, restart, desc, enabled, start, replace})`.
- Звук Lua — власність скрипта (`Context::voices`, usedRtttl/Buzzer/Vibro): кінець скрипта й `audio.stop()` зупиняють лише свої голоси
  (раніше будь-який скрипт, завершившись, глушив усіх). Сервіс-скрипт, що довго живе, — `collectgarbage()` у циклі: сміття Lua росте, поки GC не
  прибере (пам'ять тане). `m:select()` до show() діє.
- Пакет `airalert` (nilka_pkgs): «Тривога» — застосунок, сервіс (`airalert.lua --service [BASE]`, user nilka, screen) і віджет. siren.pp.ua/api/v3
  (без ключа, ліміт 50/хв): тривоги — ПО РАЙОНАХ, `alerts/<область>` їх не бачить -> для області `alerts` цілком і свої райони (core.lua);
  `activeAlertLevels` Red/Yellow -> ракети / дрони (типу цілі API не дає). Відбій — дві відповіді підряд; збій зв'язку не показується: лишається останній стан, у застосунку — час останньої відповіді.
  Тривога — `alert.lua` (повний екран 5 с, запускає сервіс через ui.launch), відбій — notify; віджет — ракета / літак / нічого.
  services в install.lua пакета: `user`, `screen`. Перевірено на вигаданому сервері (sim) і живому (Knob).
- luarunner: скрипт, що завершився мовчки (бібліотека, getopt.lua), сам закриває консоль. usbdrive: `sdRawOpen` знімає VFS картки й чекає 500 мс
  перед розмонтуванням (гонка з відкритими файлами).
- Дозволи застосунків: `permlua.cpp` (`permit`, обгортки `guard()`, `nilka.permission/request`, таблиця `perm`), мітка таску —
  `identify()`/`Tagged` у runtime.cpp; `lua --trust` — `Context::trusted`. Увесь механізм — [13-users](13-users.md).
- **Великі рядки C++ -> Lua** (27.12.2026): на ESP помилка Lua — longjmp, деструктори C++ не викликаються. Коли `lua_pushlstring` не мав пам'яті
  на копію, `std::string` (тіло HTTP, base64, вивід io.popen) губився до перезапуску — по 16 КБ за раз, на всіх платах. Великий власний рядок
  віддавати лише через `luart::pushOwned(L, s)`: він звільняє рядок і вже тоді кидає помилку.
- **`NILKA_LITE`** (27.12.2026, docs/dev/16-cardputer.md): пул дрібних об'єктів (`pool.h`); код /rom — байткод у flash без копії в RAM (`loadScript`);
  скрипти /usr — без номерів рядків; помилка браку пам'яті — «not enough memory» з ім'ям скрипта (`explain`), а не «?:-1:»;
  `ui.run_alone(cmd, ...)` — закрити екрани, виконати команду оболонки, показати підсумок і повернутись; `ui.config` вивантажує appconfig (16 КБ);
  `http.download` — те саме для завантажень застосунку: від його uid і з його дозволами (нова мітка `perm::begin`, стара зникає зі скриптом).
- **Різницю плат ховає система, а не застосунок**: `display.image_file` (з PSRAM — `Pics` у display.cpp, 2 МБ, за кадр одна; без — сирий файл у
  кадр) і `http.download`/`downloading` (з PSRAM — `Downloads` у comm.cpp: черга http у ФАЙЛ.part; без — `LuaRunnerApp::download`). Невдалі адреси
  30 с не просяться (`failedLately`, спільне для всіх скриптів). Приклад — пакет tracker 3.0.
