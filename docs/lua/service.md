# Сервіси

[Зміст](README.md)

Сервіс — програма без вікна, що працює у фоні й може стартувати разом із пристроєм: записувати температуру, чекати повідомлення, попереджати
про тривогу.

```lua
-- /flash/lua/battery_log.lua: раз на хвилину записує заряд
service.interval = 60                       -- секунди між викликами update

function nilka.update()
    local f = io.open(fs.data_dir() .. "/battery.txt", "a")
    f:write(os.date() .. " " .. battery.level() .. "\n")
    f:close()
    service.set_status(battery.level() .. " %")     -- видно в списку сервісів
end
```

```
sudo service add -u nilka /flash/lua/battery_log.lua    # додати й запустити
service battery_log log                                 # що друкує; помилки теж тут
sudo service remove battery_log
```

З екрана — Параметри → Застосунки → Сервіси → «Додати».

## Як це працює

Будь-який скрипт можна запустити як сервіс: він працює у фоні у своєму таску, переживає закриття застосунків,
стартує при ввімкненні (якщо `enabled`) і перезапускається за політикою. `print` і помилки — у системний лог
з префіксом `[ім'я]` (`service NAME log`, `dmesg`). Сервіс може відкрити полотно, як звичайний скрипт.

Додати: `service add -u nilka /flash/lua/heartbeat.lua` в оболонці, Параметри → Застосунки → Сервіси → Додати, або
`service.add(path, name, {user = "nilka"})`. Сервіс від root запускається лише зі скрипта в папці, куди пише тільки root
(`/usr`, `/etc`, `/rom`, домашня root; пакети ставлять у `/usr/apps`) — інакше звичайний користувач підмінив би скрипт
або поклав поруч модуль для `require`. Скрипт з `/flash/lua`, `/sd`, `/home/...` — лише з `user=`.
Опис — файл `/etc/services.d/NAME` (можна писати руками, потім `service reload`):
```
exec=/flash/lua/heartbeat.lua
enabled=yes             # запускати при старті
restart=on-failure      # no | on-failure | always — пауза 5..60 с (подвоюється)
desc=Мій сервіс         # необов'язково; інакше @desc / @name маніфесту
user=nilka              # від чийого імені (права на файли й дії); за замовчуванням root (лише системні папки); немає такого — не запуститься
screen=yes              # може показувати на екрані (полотно, діалоги з [ім'я]); без — діалоги дають nil
mic=yes                 # може слухати мікрофон
```

Скрипт сервісу — звичайний: власний цикл або `nilka.init/update` (з `service.interval` — секунди між update
замість `nilka.fps`). Зупинка м'яка: `service.stopping()` стає `true`, `sys.sleep` прокидається, цикл `nilka.update`
завершується, викликається `service.on_stop()`; не завершився за 5 с — перерваний. `state` зберігається в обох випадках.

```lua
service.interval = 1
function nilka.update(dt)
    service.set_status("працюю " .. sys.millis() // 1000 .. " с")
end
function service.on_stop() print("бувай") end
-- або власний цикл:  while not service.stopping() do ... sys.sleep(1000) end
```

## Спільні дані

Сервіс пакета працює від системного користувача `service`, а застосунок — від того, хто на екрані. Щоб вони бачили те саме, скрипт, який
є таким сервісом, має одну теку на весь пристрій: `config`, `state`, `fs.data_dir()` і `fs.cache_dir()` лежать у
`/var/lib/service/appdata/...`, хоч би хто його відкрив. Тому робіть застосунок і сервіс **одним скриптом** (`args = "--service"`).

- Інші програми й користувачі туди не заходять. Стан для інших віддавайте через `service.set_status`.
- Налаштування міняє користувач із `sudo`; іншого `ui.config()` попросить ввести пароль root.
- Дозволи спільні для всього пакета. «Запам'ятати» діє від користувача з `sudo`; в інших відповідь до сервісу не дійде.
- Віджет (`applet.lua`) — окремий скрипт: його налаштування в кожного свої.

Так само з власним сервісом, доданим через `service add -u service`.

## service — функції

| | |
|---|---|
| `service.name` | ім'я цього сервісу (не сервіс — ім'я файлу) |
| `service.interval` | секунди між `nilka.update` (як у Keira) |
| `service.stopping() -> bool` | сервіс просять зупинитись |
| `service.on_stop` | функція, що викликається при м'якій зупинці |
| `service.set_status(text)` | рядок стану (видно в `service`, Параметри → Застосунки → Сервіси) |
| `service.list() -> {name...}` | працюючі Lua-сервіси (як у Keira) |
| `service.all() -> {{...}}` | усі сервіси: `name desc status state builtin enabled running can_stop` (+ Lua: `script args restart restarts uptime pid since` — `since` — секунд від зміни стану) |
| `service.info(name) -> {...} \| nil` | один сервіс; `denied = "gps"` — стан приховано, бо немає [дозволу](app.md#дозволи) |
| `service.start/stop/restart(name)` | `true` або `nil, помилка`; працює і з вбудованими (`wifi`, `ssh`, `telnet`, `ftp`, `web`, `cron`) |
| `service.enable/disable(name [, now])` | як systemctl: Lua — лише автозапуск, `now` — ще й запустити/зупинити; вбудовані — увімк./вимк. |
| `service.add(script [, name [, opts]]) -> name` | новий сервіс (за замовчуванням увімкнений і запущений); `opts`: `args` (рядок або список), `enabled`, `start`, `restart`, `desc`, `user` |
| `service.remove(name)` | зупинити й видалити опис |
| `service.set_restart(name, policy)` | `no` / `on-failure` / `always` |
| `service.wait_stopped(name [, ms]) -> bool` | дочекатися зупинки Lua-сервісу (за замовч. 6000 мс) |
| `service.reload()` | перечитати `/etc/services.d` |

Приклад — `examples/lua/heartbeat.lua` (лог у `fs.data_dir()`, статус, `on_stop`).
