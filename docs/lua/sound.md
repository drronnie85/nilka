# Звук

[Зміст](README.md)

```lua
audio.tone(880, 80)                                 -- короткий писк
local m = audio.stream("/sd/media/song.mp3", {loop = true, volume = 60})
audio.pause(m)                                      -- пауза; ще раз audio.pause(m, false) — далі
if vibro.available then vibro.play("click") end
```

Не на кожному пристрої є все: перевіряйте `audio.available`, `buzzer.available`, `vibro.available`. Коли програма закінчується, її звуки замовкають самі.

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
- `sounds` — системні звуки (налаштування особисті, Параметри → Звук → Системні звуки). Події: `notify`, `error`,
  `charge`, `discharge` (USB під'єднали / від'єднали), `battery_low` (15 % і 5 %), `screenshot`, `connect`, `disconnect`
  (BT-колонка, модуль розширення). Звук події: налаштування -> тема (`sounds` у theme.lua) -> вбудований RTTTL ОС.
  Не частіше ніж раз на 2 с на подію; поки грає музика (`audio.stream`) — тиша.
  `sounds.events()`, `sounds.get(ev) -> ""` (з теми) `| "off" | шлях | RTTTL`, `sounds.set(ev, v)`, `sounds.builtin(ev)`,
  `sounds.output()` / `sounds.set_output("auto" | "speaker" | "buzzer" | "off")`, `sounds.play(ev)` (з обмеженнями),
  `sounds.preview(ev [, v]) -> true | nil, err` (одразу; без `v` — що звучить зараз).

Наприкінці скрипта зупиняються звук і вібро, які почав він сам (`audio.stop()` без аргументу — так само лише свої голоси):
сирена сервісу не замовкає, коли закривається гра.

## btaudio — Bluetooth-колонка

Через міст на співпроцесорі (Knob з прошивкою `btbridge/`); без нього `available()` — false.

- `btaudio.available` (поле), `btaudio.status() -> {state, state_name, peer, peer_name, scanning, revision}` (`state`: idle
  connecting connected streaming; `revision` змінюється з кожною зміною стану чи списку);
- `btaudio.scan()` (~10 с), `btaudio.devices() -> {{addr, name, rssi}, ...}`;
- `btaudio.connect(addr [, name])`, `btaudio.connect_last()`, `btaudio.disconnect()`, `btaudio.forget()` — лише root.
