# Діалоги й ввід тексту

> Витяг з `CLAUDE.md` -> «Архітектура». Карта всіх тем — [README](README.md). Перехресні
> посилання «вище/нижче» можуть вести в інший файл теми.

- `src/system/dialogs/ask.*` — `ui::ask(title, text, cb(bool), defaultYes = true)` / `makeAsk` (не відкриває): заголовок+текст на підкладці, кнопки в ряд Так (зелена) / Ні (червона) у групі застосунку,
  колбек через ui::post ПІСЛЯ закриття, Back — без колбека. `system/dialogs/colorpicker.*` — `ui::pickColor(title, rgb, cb)`:
  зразок #RRGGBB + смуги H (веселка з 6 двоточкових градієнтів — LV_GRADIENT_MAX_STOPS 2) / S / V (lv_slider поверх), OK;
  енкодер і ←→ змінюють вибрану смугу (вибрати — тап), без змін повертає рівно початковий колір; Lua `ui.pick_color`; шпалери —
  «Колір»/«Тло». Lua `ui.ask` -> true/false/nil. Підтвердження (за замовч. «Ні»):
  видалення файлу/папки (`fs::removeAll` — з усім вмістом), забути мережу, забути колонку.
- `src/system/dialogs/textinput.*` — `ui::TextInput(title, initial, Mode, cb)` (App): круглий — кільце символів (енкодер + тап, сторінки
  літери/123/#+=; ✕ і OK — обабіч великого символу, нижній ряд — ⇧, сторінка, розкладка, стерти), прямокутний — lv_buttonmatrix з 2D-навігацією стрілками (A — натиснути,
  B — стерти, Select — сторінка, Start — OK; ⇧ — у нижньому ряду сторінки літер). Регістр (`casing`): Lower / Shift (одна
  літера) / Caps — ⇧ по колу. Mode: Text — порожнє поле вмикає Shift (і після стирання до нуля); Plain (логіни, імена файлів,
  команда, hostname, RTTTL, текстові поля @config) і Password — ні. Lua `ui.input(.., mode)`: true/"password", "plain", "text".
- TextInput — fullscreen (статусбар закривав символи), без жестів енкодера (`spinGestures` false). На прямокутному — flex-колонка на screen(): content() виключено з розкладки
  (IGNORE_LAYOUT|HIDDEN), інакше він виштовхував клавіатуру за екран.
- Інтерактивні консольні Lua-програми: `Shell::setInput(raw)` (транспорт дає неблокуючий читач; telnet — без IAC) —
  підглянуте `interrupted` не губиться, а чекає в буфері; `readByte(timeout)` (Enter -> '\r'), `resetInput()` до/після
  команди (Terminal::submit). Lua `Context::readByte` (ставить cmdLua до open) -> `lua/termlua.cpp`: io.read/io.lines()
  з відлунням, модуль term (getkey з розбором ESC-послідовностей, кольори ANSI, alt-екран, size через ESC[6n; __gc
  відновлює термінал). Без термінала io.read -> ui.input. Демо `examples/lua/termdemo.lua`.
