# Ядро UI: ui, App, AppManager, os, sim, скріншот

> Витяг з `CLAUDE.md` -> «Архітектура». Карта всіх тем — [README](README.md). Перехресні
> посилання «вище/нижче» можуть вести в інший файл теми.

- Структура `src/` як у Keira: `system/` — ядро ОС (аналог `src/keira`: app, appmanager, ui, screen,
  `widgets/`), `apps/<name>/` — кожен застосунок у своїй папці (`desktop/`, `demos/<name>/`, `tests/<name>/`),
  `services/` — фонові сервіси (з'являться пізніше). Include від кореня `src`: `"system/app.h"`, `"apps/..."`.
- `src/system/ui.*` — LVGL-порт: події вводу розбираються в LVGL-таску під Lock → `AppManager::dispatch`;
  необроблені Rotate/стрілки/A -> ENCODER-indev (`ui::encoderIndev()`) для lv_group, POINTER-indev з `input.touchState()`.
  Інше: partial-буфери 2 x 360xN у DMA RAM, N — Параметри → Екран і звук → Додатково → Буфер екрана (20 / 30 / 40, типово 40 —
  `NILKA_UI_BUF_LINES`; prefs "display"/"buflines", діє з перезапуску; Lua `ui.buffer_lines()` -> зараз, після перезапуску,
  `ui.set_buffer_lines(n)` — root; не вистачило RAM — 20; лог `[ui] draw buffers`). Прокрутка
  Settings на Knob (12.2026), мс/кадр середнє / найдовший, вільна внутрішня RAM: 20 рядків — 64-83 / 146, 49 КБ; 30 — 55-64 / 105,
  38 КБ (з WiFi+BLE+TLS мінімум 32); 40 — 48-57 / 88, 24 КБ (мінімум 17.7 — замало запасу).
  byte-swap RGB565 у flush,
  окремий таск з `lv_timer_handler` (стек 16 КБ: 8 КБ переповнювались — тихо псували купу, падіння в чужих мʼютексах; `os::stackFree()` — запас), рекурсивний м'ютекс `ui::Lock` — будь-які lv_* ззовні тільки під ним.
  Тема — lv_theme_default dark.
- `src/system/screen.*` — `ui::screen()`: w/h, round, `safe` (на круглому — вписаний квадрат 254x254), caps.
- `src/system/app.h` + `appmanager.*` — `ui::App`: власний lv-екран, `content()` (контейнер у safe-зоні),
  `screen()` (весь екран), своя `lv_group` (віджети з onCreate додаються автоматично), колбеки
  onCreate/onShow/onHide/onDestroy/onEvent(→bool). `AppManager`: стек, start(root)/open/close, анімації
  відкриття OVER_TOP (новий виїжджає знизу поверх), закриття — за жестом (TopToBottom -> OUT_BOTTOM: застосунок
  з'їжджає, під ним попередній; інші свайпи — у свій бік), кнопкою/close() — OUT_BOTTOM; подія -> верхній app, необроблений Back закриває його (корінь — ні). App видаляється
  в LV_EVENT_DELETE свого екрана (після анімації), тож close() безпечний з onEvent/колбеків. Доступ до
  приватного — через `struct AppAccess` (friend).
- `AppManager::setRevive(fn)` (NILKA_LITE): екран, що закрився під застосунком (тека стола), відбудовується, коли застосунок закрито; `home()` і
  `openSettings()` це скасовують. onShow нижнього екрана — без мітки застосунку (`NoAppTag`): його може викликати таск скрипта.
- `nilka::os` (`os.h`) — шар ОС для спільного коду: millis/sleep/log/allocDma/startTask/RecursiveMutex/Queue.
  ESP: `os_esp.cpp`; ПК: `sim/sim_win32.cpp`. Спільний код (input, ui, застосунки) НЕ включає Arduino/FreeRTOS.
  ESP-файли SDK обгорнуті `#ifndef NILKA_SIM`. `keys.h/.cpp` — сирі кнопки (Лілка).
- Симулятор (`lib/nilka/src/sim/`): Win32 GDI вікно реалізує display/backlight/touch/encoder/keys + os на std::thread.
  Миша = тач (на круглому — лише в колі), колесо = енкодер (вниз = +), стрілки/Z/X/C/V/Backspace/Space = кнопки
  (на Knob стрілки емулюють енкодер). `src/main.cpp`: `main()` під NILKA_SIM, `setup()/loop()` на ESP.
- `ui::post(fn)` (`ui.h`) — виконати наступним циклом LVGL, можна з будь-якого таску: своя черга під м'ютексом (`runPosted` у таску
  lvgl). `lv_async_call` та інші виклики LVGL з чужого таску — лише під `ui::Lock`: без нього падав таск lvgl (таймер ще без user_data); для open/close з колбеків віджетів екрана, що видаляється.
- Скріншот: `system/screenshot.*` — `ui::captureScreen` (flushCb віддає рядки кадру до swap, повний lv_refr_now), lodepng; `NILKA_LITE` — `PngStream`, рядок за рядком, у таску lvgl (стек команди переповнювали значки), між кадрами полотна (`ui::frameDone`: буфер один, інакше — напівнамальований кадр);
  (`LODEPNG_NO_COMPILE_CPP`) -> `~/screenshots/ДАТА_ЧАС.png` (`users::dataDir`) (без часу — shot-NNN). Select+Start (Лілка), палець + поворот енкодера (Knob; не в Lua-полотні — там це керування ігор), shell `screenshot`, Lua
  `sys.screenshot`, web `/screenshot.png`. `fs::formatSd()` (esp_vfs_fat_sdcard_format) — Files -> sd/ властивості -> Format, shell `mkfs /sd`.
