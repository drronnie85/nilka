# Піни й порти

[Зміст](README.md)

```lua
-- кнопка між EXT 4 і GND вмикає світлодіод на EXT 5 (через резистор на GND)
ext.mode("EXT 4", "pullup")
while true do
    ext.write("EXT 5", 1 - ext.read("EXT 4"))     -- натиснуто — 0
    sys.sleep(20)
end
```

Звідки беруться піни і як зробити модуль — [Піни й модуль розширення](../extension.md). Щоб пін вибирав користувач, а не код, — поле
[`@config` типу `pin`](app.md#маніфест-і-налаштування).

Модулів два: **`ext`** — будь-які піни, і плати, і модуля (беріть його); **`serial`** — лише вбудований UART плати, як в Arduino.

## ext — піни розширення

GPIO, ШІМ, АЦП, I2C, SPI, UART — однаково, звідки б не були піни: модуль extbridge по ESP-NOW (Knob), роз'єм
розширення Лілки чи Grove і Cap на Cardputer (без SPI) ([протокол](../ext-protocol.md), Параметри → Пристрій → GPIO → Розширення); обидва — одночасно.

`pin` — назва: `"EXT 4"` (модуль; годиться й `"ext4"`), `"P3"` (плата; на Cardputer — `"IR"`, `"G1"`…) або число — GPIO модуля.
Перелік дозволених пінів задає сам пристрій: `ext.pins()`.

| Функція | Опис |
|---|---|
| `ext.available` | є джерело пінів |
| `ext.ready([pin])`, `ext.state()`, `ext.wait([сек [, pin]])` | модуль на зв'язку (пін плати — завжди); `"off"`/`"searching"`/`"connected"`/`"pairing"`; дочекатися (5 с) |
| `ext.info()` | модуль: `{chip, firmware, mac, i2c, spi, uart}` або nil |
| `ext.pins(["in"\|"out"\|"adc"\|"pwm" ...])` | дозволені піни, що це вміють: `{{name, label, module, gpio, input, output, adc, pwm, strapping, used, online}}`; `used` — чим зайнятий (`"uart"`, `"i2c"`, `"spi"`, `"pwm"`, `"gpio"`) або nil; модуль не на зв'язку — останній відомий перелік |
| `ext.pin(x)` | повна назва піна (`"ext4"` -> `"EXT 4"`) або nil — такого немає |
| `ext.mode(pin, "in"\|"out"\|"pullup"\|"pulldown"\|"od" [, рівень])` | режим піна |
| `ext.write(pin, 0\|1\|bool [, at])`, `ext.read(pin)` | рівень; `at` — `ext.micros()`, коли перемкнути (точно, за годинником модуля) |
| `ext.pwm(pin, hz, duty)` | ШІМ, duty 0..1 (hz 0 — вимкнути) |
| `ext.adc(pin)` | мВ |
| `ext.watch(pin [, ms])`, `ext.stream(pin, ms)`, `ext.event()` | події зміни піна (антидребезг) / потік АЦП; `{type = "pin"\|"adc", pin, value, time}` або nil |
| `ext.i2c_begin(sda, scl [, hz]) -> bus`, `ext.i2c_end(bus)`, `ext.i2c_scan(bus)`, `ext.i2c(bus, addr, wr, n)` | I2C: транзакція -> статус (0 — ок), прочитане |
| `ext.spi_begin(sck, miso, mosi [, hz [, mode]]) -> bus`, `ext.spi_end(bus)` | SPI: типово 4 МГц, mode 0; непотрібний `miso` або `mosi` — `nil` |
| `ext.spi(bus, cs, s [, n])` | обмін під CS: передати `s` і ще `n` нулів -> усе прийняте (`#s + n` байтів) або nil |
| `ext.spi_run(bus, кроки)` | кілька дій за раз, без радіо між ними ([нижче](#spi)) -> прийняте або nil |
| `ext.pulse_send(pin, {d1,d2,...} [, {first_high=, repeat=, gap=, carrier=, duty=}])` | відтворити імпульси (тривалості мкс; [433 МГц](#імпульси-433-ook), [ІЧ](#інфрачервоні-пульти); таблиця або рядок `"9000 4500 560"`) -> bool, мкс кадру |
| `ext.pulse_in(pin, 0\|1 [, мс])` | [перший імпульс](#вимірювання-імпульсів) цього рівня -> мкс або nil (типово чекає 1000 мс) |
| `ext.pulse_in(pin, {level=, count=, trigger=, timeout=})` | те саме з пуском датчика; з `count` — `{тривалості мкс}`, first_level |
| `ext.pulse_in(pin, {gap=, min=, timeout=, max=})` | пачка імпульсів до тиші ([433 МГц](#імпульси-433-ook), ІЧ) -> `{тривалості мкс}`, first_level або nil |
| `ext.uart_begin(rx, tx, baud) -> port`, `ext.uart_end(port)`, `ext.uart_write(port, s)`, `ext.uart_available(port)`, `ext.uart_read(port [, n])` | UART; непотрібний пін — `nil` або `""` |
| `ext.keep_open()` | не закривати шини й порти з кінцем скрипта |
| `ext.error()`, `ext.shutdown()` | остання помилка; усі піни — входи |
| `ext.status()` | `{enabled, has_local, state, paired, mac, channel, rtt_ms, sent, resent, received, dropped, activity, pairings}`: `resent` — загублені кадри, надіслані ще раз; `dropped` — зайві копії; `activity` — корисні повідомлення в обидва боки |
| `ext.set_enabled(bool)` | модуль увімк./вимк. |
| `ext.pair()`, `ext.pair_stop()`, `ext.forget()` | сполучення 60 с (успіх — зріс `status().pairings`) / зупинити / забути модуль |

Помилка — `false`/`nil` і текст у `ext.error()`. Шину чи порт обирає ОС за пінами; закриваються вони з кінцем
скрипта, що відкрив їх останнім. Режими пінів і ШІМ живуть і після скрипта; після обриву зв'язку модуль
повторює їх сам.

### SPI

CS — окремий пін на кожен пристрій, виходом він стає сам. Якщо на шині кілька пристроїв, спершу підніміть CS усіх — інакше
вони відповідатимуть одночасно:

```lua
ext.mode("EXT 12", "out", 1)
ext.mode("EXT 2", "out", 1)
local bus = ext.spi_begin("EXT 3", "EXT 5", "EXT 4")      -- SCK, MISO, MOSI
local r = bus and ext.spi(bus, "EXT 12", "\xF1", 1)        -- регістр VERSION у CC1101
if r then print(r:byte(2)) else print(ext.error()) end
```

Кожен виклик — це відповідь по радіо, кілька мілісекунд. Коли важить час або дій багато, віддайте їх одним списком —
модуль виконає все сам:

```lua
local r = ext.spi_run(bus, {
    {"select", "EXT 2"}, {"write", "\x25\x28"}, {"deselect"},  -- nRF24: канал 40
    {"pin", "EXT 1", 1}, {"delay", 170}, {"pin", "EXT 1", 0},  -- CE: послухати
    {"select", "EXT 2"}, {"xfer", "\x09\x00"}, {"deselect"},   -- чи був сигнал
})
```

Кроки: `select cs`, `deselect`, `xfer рядок` (прийняте — в результат), `write рядок` (прийняте не потрібне), `read n`,
`delay мкс`, `pin пін рівень`, `wait пін рівень мкс` (чекати рівня; вийшов час — nil). В одному списку — приблизно до 240 байтів
і до 100 мс пауз.

### Вимірювання імпульсів

Як `pulseIn` в Arduino: чекає початку імпульсу й міряє його цілком (той, що вже йде, пропускає).

```lua
local us = ext.pulse_in("G1", 1)                      -- імпульс рівня 1, мкс; nil — за 1000 мс не було

-- HC-SR04: trigger — пін, на який дати 1 на 10 мкс, вимір починається до цього (Echo — 5 В: через дільник)
local echo = ext.pulse_in("G1", {level = 1, trigger = "G2", timeout = 100})
print(echo and echo / 58 .. " см" or "немає відлуння")

-- ШІМ, сервосигнал, тахометр: рівно count тривалостей, рівень чергується
local d = ext.pulse_in("G1", {level = 1, count = 20})
if d and #d == 20 then
    local high, all = 0, 0
    for i, v in ipairs(d) do all = all + v if i % 2 == 1 then high = high + v end end
    print(10 * 1000000 / all .. " Гц", high / all)     -- 10 періодів
end
```

`count` — до 200; вийшов час — таблиця коротша. Вимір блокує скрипт, на пристрої він один за раз; `trigger` — на тому ж пристрої, що й
`pin`. Похибка — кілька мкс (рахують переривання, зрідка до кількох десятків), тож імпульси до ~10 мкс
можуть загубитися, а ШІМ понад ~20 кГц не виміряти. `pullup` з `ext.mode` лишається.

### Імпульси 433 (OOK)

Запис і відтворення сирих імпульсів (пульти 433 МГц, CC1101 в режимі async OOK на GDO0) робить сам модуль (RMT,
точність 1 мкс): через радіо такі таймінги не передати. Спершу налаштуйте CC1101 через SPI (вище), потім:

```lua
local durs, first = ext.pulse_in("EXT 6", {timeout = 5000})  -- GDO0; натисніть пульт
if durs and #durs > 0 then
    print(first, #durs, table.concat(durs, " "))                 -- тривалості мкс, рівень чергується
    ext.pulse_send("EXT 6", durs, {first_high = first == 1, repeat = 5, gap = 10000})  -- повторити
end
```

`pulse_in` без `level` і `count` блокує до `timeout` мс (тиша -> порожня таблиця); `gap` — пауза, що завершує кадр, `min` — фільтр глітчів,
`max` — межа країв (кадр — до 384 країв на S3, до 192 на C3; довший обрізається). `pulse_send` — до 600 тривалостей за раз, `gap` — пауза між повторами (мкс); повертається одразу, передача ще йде. Скан частоти й розбір протоколів — уже на Lua.

### Інфрачервоні пульти

Передавач — ІЧ-світлодіод (на Cardputer вбудований, пін `"IR"`), приймач — TSOP38238 чи VS1838B (його вихід на будь-який вхід). Протоколи
(NEC, Samsung, Sony, RC5, RC6, Panasonic, JVC), файли `.ir` від Flipper і вибір пінів — у бібліотеці з пакета `ir`:

```lua
local ir = require("ir")
local dev = ir.open()                                          -- піни з налаштувань «ІЧ-пульт»; або ir.open{tx = "EXT 4", rx = "EXT 5"}
dev:send{protocol = "NEC", address = 0x04, command = 0x08}     -- LG: увімкнути / вимкнути; true або nil, помилка
local code, err = dev:receive{timeout = 5000}                  -- розпізнаний код, сирий {frequency, duty, data} або nil — тиша
if code then print(ir.describe(code)) end
for _, b in ipairs(ir.load("/sd/tv.ir")) do print(b.name, ir.describe(b)) end
```

Без бібліотеки — `ext.pulse_send(pin, тривалості, {carrier = 38000, duty = 0.33})`: `carrier` (Гц) заповнює рівень 1 несучою.

## serial

`serial.supported` — чи є на платі UART (Knob — ні; не `available` — ця назва зайнята Arduino-функцією).
`serial.begin([baud [, config [, rx [, tx]]]])`, `serial.available()`, `serial.read([n])`, `serial.peek()`,
`serial.write(s | byte)`, `serial.print(...)`, `serial.println(...)`, `serial.flush()`, `serial.end()`.
