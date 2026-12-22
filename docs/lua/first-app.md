# Перший застосунок за 15 хвилин

[Довідник Lua](README.md)

Зробимо гру «Стоп!»: біла крапка бігає по колу, треба натиснути, коли вона на зеленому. Те саме дотиком на Knob і
кнопкою A на Лілці. Писати можна й без пристрою — у [симуляторі](../build.md#симулятор).

<p>
<img src="../img/knob-stop.png" width="200" alt="Гра «Стоп!» на Knob">
<img src="../img/lilka-stop.png" width="200" alt="Та сама гра на Лілці">
</p>

Знати Lua наперед не обов'язково; якщо вона для вас нова, корисно тримати поруч
[«Програмування мовою Lua»](https://www.lua.org/pil/contents.html).

## 1. Файл на пристрої

Створіть на комп'ютері файл `stop.lua` (кодування UTF-8):

```lua
function nilka.draw()
    display.clear(0x101820)
    display.text("Стоп!", display.width / 2, display.height / 2, 0xFFFFFF, 28, "center")
end
```

Скопіюйте його на пристрій — по WiFi (адреса — у Параметри → Застосунки → Сервери, пароль — користувача `nilka`):

```
scp stop.lua nilka@192.168.1.50:/home/nilka/
```

або покладіть на SD-картку. У симуляторі папка картки — `nilka_fs/sd`.

На пристрої відкрийте «Файли», знайдіть `stop.lua` і натисніть на нього. Вийти — як з будь-якого екрана: провести пальцем
згори донизу або B.

Функцію `nilka.draw` система викликає сама, 30 разів на секунду. Колір — число `0xRRGGBB`.
`display.width` і `display.height` на кожному пристрої свої, тож рахуйте координати від них.

> Змінили файл — скопіюйте його знову й запустіть. Помилка в коді — її текст буде на екрані.

## 2. Рух

`nilka.update(dt)` викликається перед кожним `draw`; `dt` — скільки секунд минуло. Множимо швидкість на `dt` —
і рух однаковий на швидкому й повільному пристрої.

```lua
nilka.fullscreen = true             -- без статусбару; лише до першого display.*

local cx, cy = display.width / 2, display.height / 2
local r = math.min(cx, cy) - 20     -- коло влазить і в круглий екран, і в прямокутний
local angle = 0

function nilka.update(dt)
    angle = (angle + 150 * dt) % 360
end

function nilka.draw()
    display.clear(0x101820)
    display.arc(cx, cy, r, 0, 360, 0x304050, 10)
    local a = math.rad(angle)
    display.fill_circle(cx + (r - 5) * math.cos(a), cy + (r - 5) * math.sin(a), 9, 0xFFFFFF)
end
```

## 3. Натискання

`controller.get_state()` каже, що зробив користувач від попереднього виклику, — кличте її раз на кадр. Поле `activate` —
«головна дія»: дотик на Knob, A на Лілці. Завдяки таким полям гра не мусить знати, на чому запущена.

```lua
local target, score = 90, 0         -- де зелена зона і скільки влучань

function nilka.update(dt)
    angle = (angle + 150 * dt) % 360
    if controller.get_state().activate then
        local miss = math.abs((angle - target + 180) % 360 - 180)
        if miss <= 15 then
            score = score + 1
            target = math.random(0, 359)
        else
            score = 0
        end
    end
end
```

## 4. Рекорд

Таблиця `state` зберігається сама, коли застосунок закривають. Першого разу її немає (`nil`):

```lua
state = state or {best = 0}
-- ...після влучання:
state.best = math.max(state.best, score)
```

## 5. Назва, іконка, налаштування

Коментарі `-- @...` на початку файлу описують застосунок. `@config` додає налаштування: система сама покаже екран для них,
а в коді значення — у таблиці `config`. Готова гра повністю:

```lua
-- @name    Stop!
-- @desc    Press when the dot is on the green
-- @icon    play
-- @config  speed number "Speed" default=150 min=60 max=400 step=10

nilka.fullscreen = true
state = state or {best = 0}

local cx, cy = display.width / 2, display.height / 2
local r = math.min(cx, cy) - 20
local angle, target, score = 0, 90, 0

function nilka.update(dt)
    angle = (angle + config.speed * dt) % 360
    if controller.get_state().activate then
        local miss = math.abs((angle - target + 180) % 360 - 180)
        if miss <= 15 then
            score = score + 1
            state.best = math.max(state.best, score)
            target = math.random(0, 359)
        else
            score = 0
        end
    end
end

function nilka.draw()
    display.clear(0x101820)
    display.arc(cx, cy, r, 0, 360, 0x304050, 10)
    display.arc(cx, cy, r, (target - 15) % 360, (target + 15) % 360, 0x40D080, 10)
    local a = math.rad(angle)
    display.fill_circle(cx + (r - 5) * math.cos(a), cy + (r - 5) * math.sin(a), 9, 0xFFFFFF)
    display.text(score, cx, cy - 34, 0xFFFFFF, 48, "center")
    display.text(_("Best: %d", state.best), cx, cy + 24, 0x8090A0, 20, "center")
end
```

Щоб гра була на робочому столі: довгий дотик (Start на Лілці) на будь-чому на столі →
«Додати…» → Ярлик → Файл… → `stop.lua`. Там само, довгим
дотиком по ярлику, відкриваються налаштування.

## 6. Українською

Тексти в коді — англійською, у `_( )`. Переклад — окремий файл поруч: `lang/stop.uk.lua`.

```lua
return {
    ["Stop!"] = "Стоп!",
    ["Press when the dot is on the green"] = "Натисни, коли крапка на зеленому",
    ["Speed"] = "Швидкість",
    ["Best: %d"] = "Рекорд: %d",
}
```

## Що далі

- Звук: `audio.tone(880, 80)` після влучання — [Звук](sound.md).
- Картинки замість кіл — [Графіка й ввід](graphics.md).
- Меню, запитання, введення тексту — [Діалоги й меню](ui.md).
- Дані з інтернету — [Мережа](network.md).
- Працювати у фоні без екрана — [Сервіси](service.md).
- Поділитись з іншими — [Пакети](packages.md).

Готові застосунки, щоб підглянути, — у [nilka_pkgs](https://github.com/drronnie85/nilka_pkgs) і в папці `examples/lua` цього
репозиторію (`bounce.lua` — м'ячики, `heartbeat.lua` — сервіс, `termdemo.lua` — програма для термінала).
