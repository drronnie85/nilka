# Автотести nilka

Сценарії працюють у ПК-симуляторі: чиста система в `build/regress`, команди — через telnet.

```powershell
powershell -File sim/run.ps1 knob -NoRun      # зібрати симулятор
python tests/regress/run.py                   # повний прогін
python tests/regress/run.py perm files        # лише названі сценарії
python tests/regress/run.py --list
```

Інший симулятор має бути закритий: порт 23 один на всіх. Після помилки дивіться `build/regress/sim.log`.

## Новий сценарій

`cases/NN_name.py`: docstring з описом і `run(t)`. Користувач `nilka` уже ввійшов.

| | |
|---|---|
| `t.sh.run(cmd)`, `t.sh.sudo(cmd)` | команда -> вивід |
| `t.lua(code)` | Lua від root |
| `t.login(user, password)` | ще один сеанс, `.run()` так само |
| `t.write(path, text)`, `t.read(path)` | файл пристрою напряму |
| `t.package(name, install, files)` | зібрати пакет у `/sd/NAME.zip` |
| `t.has / hasnt / equal / check / wait` | перевірки |
| `t.restart()` | перезапустити систему, дані лишаються |

Виправили баг — додайте перевірку, яка без виправлення не проходить.

**Не покрито:** радіо, Bluetooth, звук, швидкодія, вигляд екранів. Це перевіряється на пристрої.
