---
name: nilka-device-test
description: Run commands, Lua scripts, and UI tests on a physical nilka device over USB or SSH, and capture screenshots. Use when verifying behaviour on real hardware — running a shell/Lua snippet, driving the UI without hands, grabbing a screen, or reading the extension module's console. Covers tools/devtest, the no-password rule, and the ui.inject screenshot pattern.
---

# Тести на залізі

Інструменти — у [`tools/devtest/`](../../../tools/devtest/README.md) (pyserial + pillow). Пристрої й
порти — там само в таблиці.

## USB root-консоль

Пристрій піднімає root-консоль на USB (без пароля):

```powershell
python tools/devtest/console.py COM5 -c "free" -c "ps"
python tools/devtest/console.py COM5 --wait 8 -c "lua /home/nilka/test.lua"
```

## SSH / SCP (залити скрипт, забрати знімок)

Пристрій тримає SSH (користувач `nilka`, вхід за ключем). **Пароль НЕ вводити** — лише ключ з
`~/.ssh/authorized_keys`; перший раз `-o StrictHostKeyChecking=accept-new`.

```powershell
scp -O test.lua nilka@192.168.1.102:/home/nilka/
scp -O nilka@192.168.1.102:/tmp/shot.png .
```

## Знімки екрана

На пристрої: `screenshot /tmp/x.png`. Для UI-тесту без рук — Lua `ui.inject` штовхає події в чергу,
`screenshot` знімає. Типовий цикл:

```lua
screensaver.wake(120)                 -- не дати згаснути екрану під час тесту
ui.launch("/usr/apps/NAME/NAME.lua")
sys.sleep(1500); os.execute("screenshot /tmp/t/1.png >/dev/null")
ui.inject("key", "a")                 -- Up 0 Down 1 Left 2 Right 3 A 4 B 5; "down"/"a" теж
sys.sleep(1500); os.execute("screenshot /tmp/t/2.png >/dev/null")
```

Залити скрипт по scp, виконати через `console.py --wait N`, забрати знімки по scp, скласти:

```powershell
python tools/devtest/contact_sheet.py all.png 1.png 2.png
```

FAT оновлює розмір файлу лише при закритті — свіжий знімок/лог іноді треба забрати після паузи.
Автовхід на екрані — root для LVGL, але luarunner/шпалери — від імені сеансу (`nilka`).

## Консоль модуля розширення

```powershell
python tools/devtest/serial_read.py COM14 5 --send pair   # напр. відкрити спарування на 60 с
```

Спарувати з Кнобом: на Кнобі `ext pair` (60 с), на модулі — `pair` у його консоль, якщо вікно вже минуло.

## Правила

- Запускати симулятори/вікна лише коли користувач просить; headless `--script` і telnet — можна.
- Зупиняти лише свої процеси, за їх id.
- Перед тестом переконатися, що старого `nilka_sim` немає (два на порту 23 — «обриви»).
