# Консольні програми

[Зміст](README.md)

Програма для командного рядка: читає аргументи й текст, друкує результат. Файл у `~/bin` стає командою — `~/bin/sum.lua` запускається як `sum`:

```lua
-- скласти числа з усіх рядків: cat prices.txt | sum
local total = 0
for line in io.lines() do total = total + (tonumber(line) or 0) end
print(total)
```

Довгі аргументи (`-v`, `--output FILE`) розбирає [getopt](#getopt--розбір-аргументів), для меню й ігор у терміналі є [term](#консольні-програми-ioread-і-term).

## Lua-команди оболонки

Скрипт у `PATH` (`/usr/bin:/rom/bin:$HOME/bin`) — звичайна команда: `NAME` замість `lua NAME.lua`.
Системні команди вбудовані в прошивку — `/rom/bin` (лише читання; пакет може поставити свою версію в `/usr/bin` — вона
раніше в `PATH`): `reset`, `pkg`, `service`, `wget`, `curl`, `ping`, `nslookup`/`host`, `nc`, `hostname`, `wifi`, `ifconfig`,
`ext`, `top`, `crontab`, `prefs`, `screenshot`, `lscpu`, `lshw`, `neofetch`, `less`/`more`, `md5sum`,
`sha256sum`, `cksum`, `base64`, `hexdump` — їхній код можна брати за приклад.

- `arg[1..n]` — аргументи, `arg[0]` — шлях скрипта.
- `print` / `io.write` / `io.stdout:write` — stdout (конвеєр, `>`); `io.stderr:write` — помилки (`2>`, `2>&1`).
- `os.exit([code])` — `$?`; помилка Lua — 1.
- stdin з конвеєра чи `<` — `io.read` / `io.lines()` (кінець — `nil`).
- `os.execute(cmd) -> true|nil, "exit", code` — команда оболонки в новій оболонці (cwd і змінні — копії); вивід — у
  stdout скрипта. `os.execute()` -> `true`.
- `io.popen(cmd [, "r"]) -> file` — виконує команду одразу, вивід читається з пам'яті (`read("a"|"l"|"L"|"n"|N)`,
  `lines()`, `seek`); `io.popen(cmd, "w")` — записане (`write`) іде команді як stdin при `close()`.
  `close() -> true|nil, "exit", code`. Без `close()` команда з `"w"` не виконається.

### getopt — розбір аргументів

```lua
local getopt = require("getopt")
local opts, args = getopt(arg, {
    usage = "copy [OPTIONS] SRC DST",     -- перший рядок довідки; ім'я програми — перше слово
    desc  = _("Copy files"),
    {"r", "recursive", _("copy folders too")},
    {"o", "output", _("write to FILE"), arg = "FILE"},     -- -o F, -oF, --output F, --output=F
    {"v", "verbose", _("more output"), count = true},       -- -vvv -> 3
    {"I", "include", _("add a path"), arg = "DIR", multi = true}, -- кілька разів -> список
    {nil, "dry-run", _("only show")},                       -- лише довге: opts.dry_run
    {"m", "mode", _("mode"), arg = "M", default = "fast"},
    min = 2, max = 2,                                       -- скільки позиційних
})
```

Ключ в `opts` — довге ім'я (дефіси -> `_`), інакше коротке. Короткі можна склеювати (`-rv`), `--` — далі все позиційне.
`-h`/`--help` (якщо не зайняті) — довідка і `os.exit(0)`; помилка — повідомлення в stderr і `os.exit(2)`.
`getopt.parse(arg, spec) -> opts, args | nil, err` — без виходу; `getopt.help(spec) -> текст`.

### termui — повноекранні консольні програми

`local tu = require("termui")` (`/rom/lua`, на ньому `less` і пакет `nano`): `tu.next(s, i)` / `tu.prev(s, i)` — межі символів
UTF-8, `tu.col(s, i)` — видима ширина до байта `i` (табуляція — до кратного 4), `tu.clip(s, off, w)` — шматок рядка з
видимого стовпця, `tu.prompt(row, question) -> text | nil` — запит унизу екрана (Esc/^C — nil), `tu.lines(text) -> {рядки}, \n_в_кінці`,
`tu.char(key)` — клавіша є друкованим символом.

## Консольні програми: io.read і term

Скрипт, запущений з консолі (SSH, USB: `lua FILE`, `FILE.lua`, команда з `PATH`), читає клавіатуру
термінала — можна писати інтерактивні текстові програми й ігри (приклад — `examples/lua/termdemo.lua`).

- `io.read([fmt...])` — `"l"` рядок (за замовчуванням), `"L"` з `\n`, `"n"` число, `"a"` усе до ^D, число —
  стільки символів. Відлуння й Backspace робить nilka; ^D на порожньому рядку — `nil` (кінець вводу), ^C — переривання.
  `io.lines()` без файлу — рядки з термінала. Без термінала (запуск з Files) `io.read` відкриває діалог вводу.
  У конвеєрі (`cat data.txt | lua filter.lua`) `io.read`/`io.lines()` читають stdin без відлуння, `print` — у наступну
  стадію; `io.read("a")` віддає stdin конвеєра байт у байт (для хешів, base64). Кожен запущений скрипт видно в `ps`;
  `kill PID` перериває його (як ^C).
- `term.isatty([fd = 1])` — `0`: ввід з термінала (не конвеєр), `1`: вивід на термінал (не `|` і не `>`);
  `term.stdin()` -> `"tty"` / `"pipe"` / `"none"` (немає вводу: фонова команда `&`, запуск з Files — `io.read` відкрив би діалог).
- `term.available` — є термінал (інакше `getkey` — помилка).
- `term.getkey([timeout_ms]) -> key | nil` — одна клавіша без Enter; `nil` — час вийшов (`0` — лише перевірити).
  Клавіші: символ (`"a"`, `"я"`, `" "`), `"enter"`, `"backspace"`, `"tab"`, `"esc"`, `"up"`, `"down"`, `"left"`,
  `"right"`, `"home"`, `"end"`, `"pgup"`, `"pgdn"`, `"insert"`, `"delete"`, `"f1"`..`"f12"` (з модифікатором — `"shift+f6"`, `"ctrl+f1"`), `"ctrl+a"`..., `"alt+x"`;
  `"resize"` — вікно термінала змінилось (telnet повідомляє розмір сам): `term.size()` уже новий, перемалюйте екран.
- `term.readline([prompt]) -> text | nil` — як `io.read()`, з підказкою.
- `term.getpass([prompt]) -> text | nil` — рядок без відлуння (пароль; за замовч. підказка "Password: ").
- `term.write(...)` — без переведення рядка (як `io.write`).
- `term.clear()`, `term.clear_line()`, `term.move(col, row)` (з 1), `term.cursor(show)`, `term.alt_screen(on)` —
  окремий екран (як у `vim`/`top`: після виходу повертається попередній вміст).
- `term.color(fg [, bg])` — назва (`"red"`, `"bright_green"`, `"default"`...), `0..255` (палітра 256) або `0xRRGGBB`;
  `term.style("bold", "underline", "reverse", "dim", "italic", "blink", "reset")`, `term.reset()`.
- `term.size() -> cols, rows` — з telnet — розмір, що повідомив клієнт (`$COLUMNS`/`$LINES`), інакше питає термінал
  (немає відповіді — 80, 24).

Наприкінці скрипта колір, курсор і alt-екран відновлюються самі.
