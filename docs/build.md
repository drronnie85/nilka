# Збірка й симулятор

Як прошити пристрій уперше — у [перших кроках](start.md). Тут — решта: усі команди, симулятор, типові проблеми.

## Команди

Потрібен PlatformIO Core 6.2 або новіший. Компілятор і бібліотеки він завантажить сам.

```
pio run -e knob                  # лише зібрати -> .pio/build/knob/firmware.bin
pio run -e knob -t upload        # зібрати й прошити
pio run -e knob -t uploadfs      # data/ -> /flash: СТИРАЄ все, що було в /flash
pio run -e knob -t clean         # після зміни прапорців збірки
pio device monitor               # консоль пристрою
```

Замість `knob` — `lilka`, `lilka_enc`, `tdeck` або `headless`. Під'єднано кілька пристроїв — додайте `--upload-port COM5`.

Cardputer Adv збирається зі своїм ядром ESP-IDF, тож лише так (перша збірка — ~16 хв, теки PlatformIO — ще ~8 ГБ у `~/.pio-nilka`):

```
powershell -ExecutionPolicy Bypass -File tools/core.ps1 -t upload --upload-port COM11
```

Knob теж можна зібрати зі своїм ядром — вільно на ~30 КБ оперативної пам'яті більше (ще ~8 ГБ у `~/.pio-nilka-knob`):

```
powershell -ExecutionPolicy Bypass -File tools/core.ps1 knob_core -t upload --upload-port COM5
```

Окремі проєкти в цьому ж репозиторії:

| Папка | Що це | Команда |
|---|---|---|
| `extbridge/` | прошивка [модуля розширення](extension.md) | `pio run -d extbridge -e c3_generic -t upload` |
| `btbridge/` | прошивка другого чипа Knob — Bluetooth-колонка | `pio run -d btbridge -t upload` (USB-C іншим боком) |

Версія системи має вигляд `2026.12.17.361`: дата збірки й порядковий номер (`tools/build_number.txt` зростає з кожною збіркою).
Модуль розширення має версію такого ж вигляду, але свій лічильник — `extbridge/tools/build_number.txt`.

## Симулятор

Та сама система у вікні Windows — найшвидший спосіб пробувати зміни й писати застосунки. Потрібні Visual Studio з компонентом
«Desktop development with C++» і хоча б одна збірка прошивки (з неї беруться LVGL і Lua).

```powershell
pio run -e knob
powershell -File sim/run.ps1 knob        # або lilka, lilka_enc, tdeck, both; -Zoom 1 — менше вікно
```

| Комп'ютер | Пристрій |
|---|---|
| миша | дотик (Knob) |
| колесо | кільце енкодера |
| стрілки | стрілки; на Knob — кільце |
| Z / X / C / V | A / B / C / D |
| Backspace / Space | Select / Start |

- Файли «пристрою» — папки `nilka_fs/flash` і `nilka_fs/sd` у корені репозиторію, налаштування — `nilka_prefs.txt`. Видалили — як новий пристрій.
- WiFi вигаданий: мережа `nilka-home`, пароль `password`. Запити в інтернет при цьому справжні.
- GPS-приймач, модуль розширення й Bluetooth-колонка теж вигадані, звук — на колонки комп'ютера.
- `--kbd` — клавіатура комп'ютера працює як фізична клавіатура пристрою:
  `build\sim\Release\nilka_sim_knob.exe --zoom 2 --kbd` (запускати з кореня репозиторію).

**Без людини** — сценарій і знімок, зручно для перевірки змін:

```
nilka_sim_knob.exe --zoom 1 --script "wait 3000; enc 1; wait 500; shot menu.bmp; quit"
```

Вікна при цьому немає, щоб воно не забирало фокус; `--show` — показати його (фокус лишиться там, де був).

Команди: `wait МС`, `enc N`, `tap X Y`, `press X Y`, `release`, `drag X1 Y1 X2 Y2`, `key N` (0–3 — ↑↓←→, 4 — A, 5 — B), `btn 1|0`, `kbd КОД [МОД]`,
`type ТЕКСТ`, `shot ФАЙЛ.bmp`, `quit`.

## Якщо не збирається

| Проблема | Рішення |
|---|---|
| не знаходить `esptool` / падає в Git Bash | запускати `pio` з PowerShell |
| дивні помилки після зміни `platformio.ini` | `-t clean` і зібрати знову; не правити файл під час збірки |
| симулятор: `LNK2019` після оновлення LVGL | видалити папку `build/sim` |
| симулятор: «Не знайдено Visual Studio» | додати компонент C++ в інсталяторі Visual Studio |
