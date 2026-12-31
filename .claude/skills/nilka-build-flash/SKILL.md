---
name: nilka-build-flash
description: Build and flash the nilka firmware (Knob, Lilka, lilka_enc, headless) or the extension module (extbridge), and build the PC simulator. Use whenever the task is to compile, upload, or re-flash nilka to a board, or to build the simulator. Covers the pio invocation, build-flag clean rules, and the per-board port map.
---

# Збірка й прошивка nilka

## pio

`pio` не в PATH. Викликати: `%USERPROFILE%\.platformio\penv\Scripts\pio.exe`, **з PowerShell** (під Git Bash
pioarduino не бачить tool-esptoolpy).

Середовища: `knob` (default), `lilka`, `lilka_enc`, `tdeck`, `headless`.

```powershell
& "$env:USERPROFILE\.platformio\penv\Scripts\pio.exe" run -e knob            # зібрати
& "$env:USERPROFILE\.platformio\penv\Scripts\pio.exe" run -e knob -t upload  # прошити
```

За замовчуванням збираємо лише **knob** (швидко перевірити, що компілюється). Інші цілі — коли
доцільно або раз на кілька днів.

**Cardputer** — зі своїм ядром ESP-IDF, лише так (звичайний `pio run -e cardputer` зупиниться з підказкою):

```powershell
powershell -ExecutionPolicy Bypass -File tools\core.ps1                              # зібрати
powershell -ExecutionPolicy Bypass -File tools\core.ps1 -t upload --upload-port COM11 # прошити
```

**Knob зі своїм ядром** (+30 КБ RAM): `tools\core.ps1 knob_core [-t upload --upload-port COM5]`.

Перша збірка й кожна зміна `tools/sdkconfig.НАЗВА` — ~16 хв, далі — як звичайна.

## Порти

| Ціль | env | Порт |
|---|---|---|
| Knob | `knob` | COM5 |
| Лілка v2 | `lilka` | COM6 |
| `lilka_enc` | `lilka_enc` | COM8 |
| Cardputer Adv | `cardputer` (`tools/core.ps1`) | COM11 |
| Модуль (S3 Zero) | — | `pio run -d extbridge -e s3_cardputeradv -t upload --upload-port COM14` |
| Модуль (C3 SuperMini) | — | `pio run -d extbridge -e c3_generic -t upload --upload-port COM7` |

## Правила (важливо)

- Після зміни build-прапорців — **clean** (`-t clean`), інакше стара конфігурація лишається.
- **НЕ редагувати `platformio.ini` під час збірки** — pio чистить build посеред компіляції.
- **НЕ запускати `-t upload -t uploadfs` разом.** uploadfs (`pio run -e knob -t uploadfs`) перезаписує
  весь розділ /flash з `data/` — дозволено без питань.
- pio може перезаписати `.gitignore` (бачили після lib_deps). **Після кожної збірки:** `git checkout -- .gitignore`
  і перевірити `git status`.
- Після оновлення LVGL — видалити `build/sim` (старі дати файлів -> MSBuild не перекомпілює -> LNK2019).

## Симулятор (ПК)

```powershell
powershell -File sim/run.ps1 knob -NoRun          # лише зібрати (CMake + MSVC, VS C++ workload)
powershell -File sim/run.ps1 knob -Zoom 2         # зібрати й запустити (лише коли користувач просить)
```

НЕ запускати вікна `nilka_sim` без прохання — звичайно тільки збирати. Сценарій без людини —
`nilka_sim_knob.exe --script "..."` (див. CLAUDE.md, розділ «Збірка»).
