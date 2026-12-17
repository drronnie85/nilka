# Піни й порти

[Зміст](README.md)

```lua
-- кнопка між EXT 4 і GND вмикає світлодіод модуля
ext.mode("EXT 4", "pullup")
while true do
    ext.write("LED", ext.read("EXT 4"))     -- натиснуто — 0; світлодіод модуля C3 світить нулем
    sys.sleep(20)
end
```

Звідки беруться піни і як зробити модуль — [Піни й модуль розширення](../extension.md). Щоб пін вибирав користувач, а не код, — поле
[`@config` типу `pin`](app.md#маніфест-і-налаштування).

Модулів два: **`ext`** — будь-які піни, і плати, і модуля (беріть його); **`serial`** — лише вбудований UART плати, як в Arduino.

## ext — піни розширення

GPIO, ШІМ, АЦП, I2C, UART — однаково, звідки б не були піни: модуль extbridge по ESP-NOW (Knob) чи роз'єм
розширення Лілки ([протокол](../ext-protocol.md), Параметри → Пристрої → Розширення); обидва — одночасно.

`pin` — назва: `"EXT 4"` (модуль; годиться й `"ext4"`), `"P3"` (плата), `"LED"` (підпис на модулі) або число — GPIO модуля.
Перелік дозволених пінів задає сам пристрій: `ext.pins()`.

| Функція | Опис |
|---|---|
| `ext.available` | є джерело пінів |
| `ext.ready([pin])`, `ext.state()`, `ext.wait([сек [, pin]])` | модуль на зв'язку (пін плати — завжди); `"off"`/`"searching"`/`"connected"`/`"pairing"`; дочекатися (5 с) |
| `ext.info()` | модуль: `{chip, firmware, mac, i2c, uart}` або nil |
| `ext.pins(["in"\|"out"\|"adc"\|"pwm" ...])` | дозволені піни, що це вміють: `{{name, label, module, gpio, input, output, adc, pwm, strapping, used, online}}`; `used` — чим зайнятий (`"uart"`, `"i2c"`, `"pwm"`, `"gpio"`) або nil; модуль не на зв'язку — останній відомий перелік |
| `ext.pin(x)` | повна назва піна (`"ext4"` -> `"EXT 4"`) або nil — такого немає |
| `ext.mode(pin, "in"\|"out"\|"pullup"\|"pulldown"\|"od" [, рівень])` | режим піна |
| `ext.write(pin, 0\|1\|bool [, at])`, `ext.read(pin)` | рівень; `at` — `ext.micros()`, коли перемкнути (точно, за годинником модуля) |
| `ext.pwm(pin, hz, duty)` | ШІМ, duty 0..1 (hz 0 — вимкнути) |
| `ext.adc(pin)` | мВ |
| `ext.watch(pin [, ms])`, `ext.stream(pin, ms)`, `ext.event()` | події зміни піна (антидребезг) / потік АЦП; `{type = "pin"\|"adc", pin, value, time}` або nil |
| `ext.i2c_begin(sda, scl [, hz]) -> bus`, `ext.i2c_end(bus)`, `ext.i2c_scan(bus)`, `ext.i2c(bus, addr, wr, n)` | I2C: транзакція -> статус (0 — ок), прочитане |
| `ext.uart_begin(rx, tx, baud) -> port`, `ext.uart_end(port)`, `ext.uart_write(port, s)`, `ext.uart_available(port)`, `ext.uart_read(port [, n])` | UART; непотрібний пін — `nil` або `""` |
| `ext.keep_open()` | не закривати шини й порти з кінцем скрипта |
| `ext.error()`, `ext.shutdown()` | остання помилка; усі піни — входи |
| `ext.status()` | `{enabled, has_local, state, paired, mac, channel, rtt_ms, sent, resent, received, dropped, pairings}` |
| `ext.set_enabled(bool)` | модуль увімк./вимк. |
| `ext.pair()`, `ext.pair_stop()`, `ext.forget()` | сполучення 60 с (успіх — зріс `status().pairings`) / зупинити / забути модуль |

Помилка — `false`/`nil` і текст у `ext.error()`. Шину чи порт обирає ОС за пінами; закриваються вони з кінцем
скрипта, що відкрив їх останнім. Режими пінів і ШІМ живуть і після скрипта; після обриву зв'язку модуль
повторює їх сам. Приклад — `data/lua/c3led.lua` (світлодіод на C3: тап — увімк./вимк.).

## serial

`serial.supported` — чи є на платі UART (Knob — ні; не `available` — ця назва зайнята Arduino-функцією).
`serial.begin([baud [, config [, rx [, tx]]]])`, `serial.available()`, `serial.read([n])`, `serial.peek()`,
`serial.write(s | byte)`, `serial.print(...)`, `serial.println(...)`, `serial.flush()`, `serial.end()`.
