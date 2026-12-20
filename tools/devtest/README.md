# Інструменти для тестів на залізі

Скрипти, якими Claude (і людина) ганяють nilka без рук: прогнати команди через USB-консоль,
послухати модуль, скласти знімки екрана. Раніше вони жили в тимчасовій папці й зникали між сесіями —
тепер тут, у репозиторії.

Залежності: `pip install pyserial pillow`.

## Пристрої (поточний стенд)

| Пристрій | Порт | IP | Прошивка |
|---|---|---|---|
| Knob | COM5 | 192.168.1.102 | `pio run -e knob -t upload` |
| Лілка v2 | COM6 | 192.168.1.101 | `pio run -e lilka -t upload` |
| `lilka_enc` | COM8 | — | `pio run -e lilka_enc -t upload` |
| Модуль розширення (S3 Zero) | COM14 | — (ESP-NOW) | `pio run -d extbridge -e s3_cardputeradv -t upload --upload-port COM14` |
| Модуль розширення (C3 SuperMini) | COM7 | — (ESP-NOW) | `pio run -d extbridge -e c3_generic -t upload --upload-port COM7` |

Порти — на машині розробника; скрипти беруть порт аргументом, нічого не захардкоджено.

## USB-консоль пристрою — `console.py`

Пристрій піднімає root-консоль на USB (serialconsole, без пароля). Прогнати команди:

```powershell
python tools/devtest/console.py COM5 -c "free" -c "ps"
python tools/devtest/console.py COM5 --wait 8 -c "lua /home/nilka/test.lua"
python tools/devtest/console.py COM5 -f cmds.txt
```

`--wait` — скільки секунд збирати вивід після кожної команди (типово 1.5; для Lua-скриптів більше).

## Консоль модуля розширення — `serial_read.py`

Модуль має власну текстову консоль по USB (кадри A5 5A — бінарні, решта — текст). Послухати / надіслати:

```powershell
python tools/devtest/serial_read.py COM14 5                # читати 5 с
python tools/devtest/serial_read.py COM14 5 --send pair    # команда + читання (напр. відкрити спарування)
```

> DTR/RTS обидва скрипти тримають опущеними: їх зміна скидає ESP32-C3 і може лишити модуль у
> завантажувачі. Якщо таке сталося — `esptool --before no_reset --after watchdog_reset chip_id`.

## Знімки екрана — `contact_sheet.py`

На пристрої `screenshot /tmp/x.png` знімає екран; забрати через scp і скласти в один аркуш:

```powershell
python tools/devtest/contact_sheet.py all.png shot1.png shot2.png
```

## SSH / SCP до пристрою

Пристрій тримає SSH (порт 22, користувач `nilka`, вхід за ключем з `~/.ssh/authorized_keys`).
Залити скрипт і забрати знімок:

```powershell
scp -O nilka@192.168.1.102:/tmp/shot.png .
scp -O test.lua nilka@192.168.1.102:/home/nilka/
```

Перший раз прийняти ключ хоста: додати `-o StrictHostKeyChecking=accept-new` (або скористатися
mDNS-ім'ям пристрою). Пароль не вводимо — лише ключ (див. CLAUDE.md, правила тестування).

## Симулятор (без заліза)

Збірка й знімки з ПК — у `sim/run.ps1` (див. CLAUDE.md, розділ «Збірка»):

```powershell
powershell -File sim/run.ps1 knob -NoRun          # лише зібрати
nilka_sim_knob.exe --zoom 1 --script "wait 1500; enc 1; tap 180 180; shot f.bmp; quit"
```
