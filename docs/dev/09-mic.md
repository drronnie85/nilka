# Мікрофон

> Витяг з `CLAUDE.md` -> «Архітектура». Карта всіх тем — [README](README.md). Перехресні
> посилання «вище/нижче» можуть вести в інший файл теми.

- Мікрофон (`nilka::mic`, `mic.h`, 12.2026; `NILKA_HAS_MIC`, Knob: PDM CLK45 DATA46, лівий канал): I2S0 (PDM на прийом уміє лише він, тому динамік —
  I2S1), 16 кГц моно. Таск "mic" живе, поки є слухачі (`Listener`, `Recorder`): зріз постійної складової, підсилення (prefs "mic"/"gain", типово 26 дБ),
  кільце 4 с у PSRAM; перші 200 мс — викидаються. `level`, `spectrum` (FFT 512, лог. смуги), `record` — WAV таском "mic rec" (заголовок
  оновлюється раз на 10 с). Вимикач — prefs "mic"/"enabled" (root). Lua `mic.*` (`lua/miclua.cpp`), сервісу треба `mic=yes` (`Context::mic`, як screen).
  Червоний значок у статусбарі малює сам statusbar.cpp (`watchMic`, "sys:mic") — не віджет. sim — вигаданий голос (`sim/sim_mic.cpp`).
  Параметри -> Звук -> Мікрофон (`rom/apps/sound`). Перевірено на Knob. Пакет `recorder` (Диктофон, записи — ~/recordings). Не зроблено:
  `m:pitch()`, `mic.on_sound` (сплеск), шумомір, спектр-шпалери, голос -> Home Assistant.
