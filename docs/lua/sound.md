# Звук

[Зміст](README.md)

```lua
audio.tone(880, 80)                                 -- короткий писк
local m = audio.stream("/sd/media/song.mp3", {loop = true, volume = 60})
audio.pause(m)                                      -- пауза; ще раз audio.pause(m, false) — далі
if vibro.available then vibro.play("click") end
```

Не на кожному пристрої є все: перевіряйте `audio.available`, `mic.available`, `buzzer.available`, `vibro.available`. Коли програма закінчується, її звуки замовкають самі.

## audio, buzzer, vibro

Кожен модуль має `available`.

- `audio.load(path) -> sound | nil, err` — WAV, MP3, MOD, MIDI цілком (до 20 с);
  `sound.seconds/rate/channels`, `sound:play(opts)`, `sound:free()`.
- `audio.stream(path [, opts]) -> voice` — музика будь-якої довжини.
- `audio.play(sound [, opts]) -> voice`; `opts` — гучність 0..100 або `{volume, loop, speed}`.
- `audio.tone(freq, ms [, wave [, volume]]) -> voice`; `wave`: `"square"`, `"sine"`, `"triangle"`, `"saw"`,
  `"noise"`; `ms = 0` — доки не `stop`.
- `audio.freq(voice, hz)`, `audio.stop([voice])`, `audio.playing([voice])`, `audio.volume([v])`,
  `audio.pause(voice [, bool])`, `audio.position(voice)`, `audio.duration(voice)`.
- `buzzer.play(freq [, ms])`, `buzzer.play_melody({{freq, size}, ...}, tempo)`, `buzzer.stop()`,
  `buzzer.playing()`, `buzzer.hardware`; ноти `notes.C4`, `notes.AS5`, `notes.REST`…
- `vibro.play(effect)` — 1..123 (DRV2605) або `"click"`, `"sharp"`, `"bump"`, `"double"`, `"triple"`, `"tick"`,
  `"buzz"`, `"alert"`; `vibro.pulse(ms [, strength])`, `vibro.stop()`.
- `rtttl.play(text [, {wave = "sine", output = "auto", volume = 60}]) -> true | nil, err` — мелодія RTTTL
  (рингтони Nokia: `"name:d=4,o=5,b=120:8e6,8p,c#.,2g"` — тривалість, нота a..g/h, `p` — пауза, `#`, октава, `.` — x1.5;
  типово d=4, o=6, b=63). `output`: `"auto"` — динамік, якщо є, інакше баззер; `"speaker"` (тон `wave`) / `"buzzer"`.
  Нова мелодія скасовує попередню. `rtttl.stop()`, `rtttl.playing()`,
  `rtttl.parse(text) -> {{freq, ms}, ...}, name | nil, err`.
- `sounds` — системні звуки (налаштування особисті, Параметри → Екран і звук → Системні звуки). Події: `notify`, `error`,
  `charge`, `discharge` (USB під'єднали / від'єднали), `battery_low` (15 % і 5 %), `screenshot`, `connect`, `disconnect`
  (BT-аудіо, модуль розширення). Звук події: налаштування -> тема (`sounds` у theme.lua) -> вбудований RTTTL ОС.
  Не частіше ніж раз на 2 с на подію; поки грає музика (`audio.stream`) — тиша.
  `sounds.events()`, `sounds.get(ev) -> ""` (з теми) `| "off" | шлях | RTTTL`, `sounds.set(ev, v)`, `sounds.builtin(ev)`,
  `sounds.output()` / `sounds.set_output("auto" | "speaker" | "buzzer" | "off")`, `sounds.play(ev)` (з обмеженнями),
  `sounds.preview(ev [, v]) -> true | nil, err` (одразу; без `v` — що звучить зараз).

Наприкінці скрипта зупиняються звук і вібро, які почав він сам (`audio.stop()` без аргументу — так само лише свої голоси):
сирена сервісу не замовкає, коли закривається гра.

## mic — мікрофон

Записати голос, виміряти гучність, намалювати спектр. Мікрофон є в Knob і Cardputer Adv; у Лілці немає (`mic.available`).
У Cardputer одна мікросхема на мікрофон і динамік: поки йде запис, звуку немає.

```lua
local r = assert(mic.record("/sd/media/note.wav", {max = 60, silence = 3}))  -- до хвилини або до 3 с тиші
while r:state() == "recording" do sys.sleep(100) end
audio.stream("/sd/media/note.wav")
```

Звук — 16 кГц, моно, 16 біт (`mic.rate`): для голосу досить, хвилина займає близько 2 МБ. Рівні — у децибелах відносно максимуму: 0 —
найгучніше, що можна записати, тиша в кімнаті — близько -40. Це не справжня гучність у дБ, як у шумоміра.

**Запис у файл** іде у фоні:

| Функція | Опис |
|---|---|
| `mic.record(path [, opts]) -> r \| nil, err` | почати запис WAV. `opts`: `max` — найбільше секунд; `silence` — зупинитися після стількох секунд тиші; `threshold` (типово -35) — що тихіше за це, те тиша |
| `r:stop()` | дописати файл. Програма закінчилась — запис зупиниться сам |
| `r:pause([bool])` | пауза / далі (`false`) |
| `r:seconds()` | скільки записано |
| `r:state() -> state [, err]` | `"recording"`, `"paused"`, `"done"`, `"error"` |
| `r:level([ms])` | гучність зараз (як `m:level`) |

**Слухати без запису:**

```lua
local m = assert(mic.open())
function nilka.draw()
    display.clear()
    for i, db in ipairs(m:spectrum(16)) do                     -- стовпчики спектра
        local h = math.max(2, (db + 80) * 2)
        display.fill_rect(40 + i * 16, 240 - h, 12, h, 0x00C8FF)
    end
end
```

| Функція | Опис |
|---|---|
| `mic.open() -> m \| nil, err` | увімкнути мікрофон. Кілька програм можуть слухати одночасно |
| `m:level([ms = 100]) -> rms, peak` | середня й найбільша гучність за останні `ms` (до 1000) |
| `m:spectrum([n = 16]) -> {дБ, ...}` | `n` смуг (до 64) від 80 Гц до 8 кГц |
| `m:read(ms) -> рядок \| nil, err` | дочекатися `ms` мілісекунд звуку: семпли `"<i2"` підряд (`string.unpack`) |
| `m:close()` | більше не потрібен (кінець програми закриває сам) |
| `mic.active()`, `mic.enabled()`, `mic.gain()` | чи хтось слухає; чи дозволено в налаштуваннях; підсилення, дБ |
| `mic.set_enabled(bool)`, `mic.set_gain(db)` | лише root; підсилення — 0..`mic.gain_max` |

**Приватність.** Поки мікрофон працює, у статусбарі червоний значок; програма не може його прибрати (але весь статусбар ховає
`nilka.fullscreen`). Сервіс слухає лише з дозволом `mic=yes`. Вимкнути мікрофон для всіх: Параметри → Екран і звук → Мікрофон.

## btaudio — Bluetooth-аудіо (колонка, навушники)

Через міст на співпроцесорі (Knob з прошивкою `btbridge/`); без нього `available` — false.

- `btaudio.supported` (поле: плата з мостом), `btaudio.available` (поле: міст відповів), `btaudio.status() -> {state, state_name, peer, peer_name, scanning, revision}` (`state`: idle
  connecting connected streaming; `revision` змінюється з кожною зміною стану чи списку);
- `btaudio.scan()` (~10 с), `btaudio.devices() -> {{addr, name, rssi}, ...}`;
- `btaudio.enabled` (поле), `btaudio.set_enabled(on)` — root, зберігається: вимкнений не тримає таска й порту моста (~4,6 КБ внутрішньої
  RAM). Міст, що мовчить 30 с, вимикається сам до перезапуску (або `set_enabled(true)`);
- `btaudio.connect(addr [, name])`, `btaudio.connect_last()`, `btaudio.disconnect()`, `btaudio.forget()` — лише root.
