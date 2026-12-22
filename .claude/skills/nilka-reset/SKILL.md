---
name: nilka-reset
description: Bring a physical nilka device back to a clean factory state and set it up again - full backup, factory reset keeping WiFi, SSH key for user nilka, package index update, nano and lc. Use when the user asks to zero, wipe, factory-reset or "обнулити" nilka (Knob or Lilka).
---

# Обнулити nilka

Бекап → скидання (WiFi лишається) → ключ SSH → пакети. Усе через USB root-консоль, з PowerShell у корені репозиторію.
Порт: Knob COM5, Лілка COM6. Якщо пристрій не названо і під'єднані обидва — спитати, який.

Скидання **незворотне без копії**: зникають усі користувачі й паролі, `/etc` (зокрема `sudoers`, розклад), `/usr` (пакети),
весь `/home` (файли, стіл, налаштування, архіви в `~`), `/tmp`, сполучення з модулем розширення, ключі хоста SSH.
Лишаються: мережі WiFi, `/sd/backup`, решта в корені картки, `/flash/lua`.
Прохання обнулити або виклик `/nilka-reset` — це згода на скидання названого пристрою; питати ще раз лише тоді, коли копія не вдалася
чи в `/home` є щось несподівано велике, чого немає в копії.

## 1. Копія

```powershell
python tools/devtest/console.py COM5 --wait 3 -c "backup -n" -c "df -h"
python tools/devtest/console.py COM5 --wait 30 -c "backup; echo rc=`$?" -c "backup -l"
```

Далі — лише якщо `rc=0` і в `backup -l` є новий файл у **`/sd/backup`** (запам'ятати його ім'я). Якщо `rc=1`, пропущено частину
файлів: показати користувачеві й спитати. `rc` ще немає — копія не закінчилась: повторити `backup -l` пізніше, не скидати.
Без картки копія йде у `/flash/backup`; скидання її теж не чіпає.

## 2. Скидання

```powershell
python tools/devtest/console.py COM5 --wait 3 -c "reset --keep-wifi -n"
python tools/devtest/console.py COM5 --wait 20 -c "reset --keep-wifi -y --reboot"
```

У виводі `-n` не повинно бути `/sd/backup`, а рядок `WiFi networks are kept` має бути. Перезапуск і підключення до WiFi — до пів хвилини.
Перевірити:

```powershell
python tools/devtest/console.py COM5 --wait 2 -c "uptime" -c "ip" -c "date" -c "ls -a /home/nilka" -c "backup -l"
```

## 3. Ключ SSH

Консоль USB — це root, тому шлях повний (`~` тут — `/home/root`). `chmod`/`chown` не потрібні: прав у ФС немає.

```powershell
python tools/devtest/console.py COM5 -c "mkdir -p /home/nilka/.ssh" -c "grep -q local-20250804 /home/nilka/.ssh/authorized_keys || echo ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIPtBBo0xSMvXYd242WqDF6/2g7eYYSWPZaC7ic1OyLH2 local-20250804 >> /home/nilka/.ssh/authorized_keys" -c "cat /home/nilka/.ssh/authorized_keys"
```

Має бути рівно один рядок з цим ключем. Ключ хоста після скидання новий, тож старий запис на ПК заважатиме:
`ssh-keygen -R АДРЕСА` (адреса — з `ip`).

## 4. Пакети

Потрібні мережа й правильний час (TLS): якщо `date` показує не сьогодні, зачекати.

```powershell
python tools/devtest/console.py COM5 --wait 15 -c "pkg update" -c "pkg install nano lc" -c "pkg list"
```

## Наприкінці сказати користувачеві

- ім'я копії і як повернути все: `sudo restore -r ФАЙЛ`; один файл — `sudo restore ФАЙЛ /home/nilka/…`;
- паролі знову типові — змінити (`passwd`);
- модуль розширення треба сполучити заново (`ext pair`), якщо він є;
- що не вдалося або не перевірено.
