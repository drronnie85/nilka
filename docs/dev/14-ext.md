# Модуль розширення (ext)

> Витяг з `CLAUDE.md` -> «Архітектура». Карта всіх тем — [README](README.md). Перехресні
> посилання «вище/нижче» можуть вести в інший файл теми.

- Модуль розширення (`extbridge/`, окремий PlatformIO-проєкт, envs `c3_generic` (SuperMini, усі піни) і `s3_cardputeradv` (S3-Zero: лише Cap + Grove, GPIO 1-13; hardware/s3-cap-module), плати — `extbridge/src/boards/`; протокол — docs/ext-protocol.md): GPIO/ШІМ/АЦП/I2C/SPI/UART
  для Knob (пінів назовні немає) і будь-якого хоста, як у Klipper — модуль виконавець з годинником мкс, `M_AT` — команда в момент,
  стеження за пінами/АЦП-потік — на модулі. Спільний код без залежностей — `lib/nilkaext` (extproto.h — повідомлення, Writer/Reader,
  Deframer A5 5A+CRC16; extlink — go-back-N, вікно 8, RTO 40..640 мс; extcrypto — X25519+SHA256 через PSA, бо IDF 6/mbedtls 4
  ховає mbedtls_ecdh). extbridge підключає її `lib_deps = symlink://../lib/nilkaext`. Транспорти модуля: ESP-NOW (шифрований LMK
  після сполучення: BOOT 2 с -> S/O -> шифрований H) і USB CDC (кадри A5 5A, інші байти — консоль). Хост мовчить 2 с — піни
  у безпечний стан. Модуль без хоста 3 с перебирає канали 1-13 за маяком B. Перевірка з ПК — `extbridge/tools/exttool.py COMx`.
  C3 SuperMini користувача — COM7 (USB-JTAG). Відкривати порт з dtr=rts=False: зміна DTR/RTS скидає C3 і може лишити
  в завантажувачі (тоді `esptool --before no_reset --after watchdog_reset chip_id`). По USB на залізі перевірено (exttool).
  Knob <-> C3 по ESP-NOW на залізі працює (12.2026): сполучення, RTT ~3.5 мс, GPIO/АЦП/blink, перезапуск модуля -> replay.
  Час у циклах — лише знакова різниця (int32_t(now - t)): мітку часто ставлять пізніше за `now` проходу (це ламало сполучення).
  Тест Link на ПК (втрати 0-50%) — проходив. Зібрано c3+s3; на залізі НЕ перевірено.
  Виконавець повідомлень — `extp::Executor` (lib/nilkaext/extexec, лише Arduino): спільний для extbridge і власних пінів Лілки.
  Хост: `nilka::ext` (ext.h/ext.cpp спільне; ext_esp.cpp — ESP-NOW + Executor на `NILKA_EXT_PINS` (Лілка P3-P8: 48 47 21 14 13 12,
  Wire1 / Serial2 — той самий UART2, що nilka::uart); sim/sim_ext.cpp — вигаданий модуль з власним Link). Таск "ext" (6 КБ PSRAM,
  core 0, prio 4) під Guard: маяк B 200 мс, H 300 мс, CLOCK 500 мс (зсув — мін. RTT з 8 вибірок), тиша 3 с — новий сеанс.
  `LinkStats::activity` — повідомлення без CLOCK/IDENTIFY (вони ходять завжди): ним блимає аплет, кадри sent/received для цього не годяться.
  Радіокадри дорогі (wifi + ext на ядрі 0): UART модуль збирає до паузи 5 мс / 60 мс, ack — до 10 мс або 4 кадри, таск спить `Link::waitMs`
  (GPS 9600 до цього — ~120 кадрів/с, ~35% ядра 0).
  Запити з тегом -> Waiter + os::Signal (0.6 с; ERROR з тим самим pin/bus будить одразу). Журнал налаштувань (map id<<8|pin) —
  replay після W+словника. `wifi::holdRadio` — лічильник: STA без сну навіть із вимкненим WiFi. Сполучення автоматичне (перший O).
  Shell `ext` (cmd_ext.cpp, EXT_COMMANDS), Settings -> Пристрої -> Розширення (`rom/apps/extension`). Перевірено в sim (telnet): pair, info, GPIO,
  перемичка, АЦП, I2C scan/xfer, UART, watch/stream/events, blink (крок 100 мс), off/on -> replay.
  Плата й модуль — одночасно (12.2026, перемикача source немає): пін — GPIO модуля або GPIO | `ext::LOCAL`, для людей — назви `P3` / `EXT 4`
  (`pinByName/pinName`); `ext::pins(need)` — дозволені піни (модуль надсилає свої — extbridge/src/board.h; останній словник — prefs "ext"/"dict"),
  з позначкою, чим зайняті. Шину/порт обирає ОС: `i2cOpen(sda, scl)`, `uartOpen(rx, tx, baud)` -> номер; Lua закриває їх з кінцем скрипта
  (власник — останній, `ext.keep_open()`). @config тип `pin` (`need=in,out,adc,pwm`) — вибір в appconfig.lua. Лілка: ext — UART1, Lua serial — UART2.
  Lua `ext.*` (lua/extlua.cpp). Світлодіодом модуль керує сам (C3 — синій GPIO8, S3 — RGB GPIO21): лише стан, хосту не віддаємо, у переліку пінів немає.
  SPI (12.2026): `M_SPI_XFER` — кроки (`SpiOp`: select/xfer/write/read/delay/pin/wait), модуль виконує підряд без радіо; `spiOpen/spiTransfer/
  spiSequence`, Lua `ext.spi_begin/spi/spi_run`. CS — звичайний вихід. Для Hydra RF (S3 Cap): SCK 3, MISO 5, MOSI 4, CC1101 CS 12 GDO0 6,
  nRF24 CS 2 CE 1. Запису/відтворення імпульсів GDO0 ще немає. На залізі НЕ перевірено.
  Імпульси: тривалості — `M_PULSE_LOAD` шматками (до 600), `M_PULSE_SEND` — повтори, пауза, несуча (ІЧ; `rmtSetCarrier(pin, true, false, ...)`: третій аргумент — active_low, опис у ядрі бреше; з `true` несуча йшла в паузах, телевізор не чув). Модуль зі старою
  прошивкою LOAD не знає («unsupported») — прошити. ІЧ — пакет `ir` (nilka_pkgs): бібліотека + застосунок «ІЧ-пульт»; sim: надіслане віддає
  наступне захоплення, сценарій 35. Прийом справжнім приймачем не перевірено.
  Lua `ext.pulse_in` — одна на два способи: пачка до тиші (`M_PULSE_CAPTURE`, RMT) і рівно N тривалостей без тиші (`M_PULSE_IN`, переривання
  GPIO: `edgeIsr` в extexec.cpp; `trigger` — пуск датчика). Старий модуль відповідає «unsupported» — прошити. Перевірено на Cardputer власним ШІМ:
  50 Гц — 20 кГц, похибка 1-7 мкс (зрідка до ~40); на модулі й зі справжнім датчиком — ні. Сценарій 43.
  ШІМ: роздільність рахувати від 40 МГц (такт ledc в Arduino — кварц), інакше понад ~2,4 кГц ledcAttach відмовляє.
  Тест UART — examples/lua/extuart.lua; консоль модуля `spy` (за замовч. on) друкує UART_WRITE/UART_DATA. Модуль бере канал
  з маяка B хоста (сидів на сусідньому каналі — чув із втратами ~30%).
  Статусбар: віджет extension (значок shuffle праворуч перед WiFi; зелений/сірий/синій) — лише коли джерело — модуль.
- Спільна шина SPI (12.2026, `NILKA_EXT_SHARED_SPI`, T-Deck): SCK/MISO/MOSI з `NILKA_EXT_PINS` — це шина екрана, тож Executor не чіпає
  її пінів (`CAP_SHARED`), а додає до SPI2 ще один пристрій (`extp::SharedSpi`, `DisplayBus` в ext_esp.cpp) і займає її лише від
  `select` до `deselect`; список кроків, що лишає CS опущеним, — помилка. `wait` BUSY ставити до `select`, інакше екран чекатиме.
  `CAP_IDLE_UP` — пін у спокої підтягнутий (CS, RESET). API для Lua те саме, що й з модулем. На залізі не перевірено.
