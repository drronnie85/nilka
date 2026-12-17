# nilka

Операційна система в стилі Лілки/KeiraOS на LVGL 9 для двох пристроїв:

- **JC3636K518 Knob** — круглий екран 360×360, тач, енкодер (клон Waveshare ESP32-S3-Knob-Touch-LCD-1.8);
- **Лілка v2** — 280×240, 10 кнопок.

Та сама ОС і ті самі застосунки на обох: меню-карусель на круглому, список на прямокутному.

## Можливості

- Файловий менеджер (flash, SD, /home), текстові файли;
- MadPlayer — музика (WAV/MP3/MOD/MIDI), зображення (BMP/PNG/JPEG/GIF) і відео (MJPEG) папки підряд;
- «Термінал» — оболонка прямо на екрані (кольори, `lc`, `nano`, `less`, `top`); фізична клавіатура з розкладками en/uk
  (поки в симуляторі: `nilka_sim_knob.exe --kbd`; BLE — далі);
- шпалери під усіма екранами: колір, зображення/GIF (центр/плитка/розтягнути/вписати/заповнити) або Lua-скрипт;
  Lua-сервіси (`service`, `/etc/services.d`: фонові скрипти з автозапуском і перезапуском); робочий стіл (`~/desktop`, ярлики на будь-які файли); скидання налаштувань;
  знімки екрана (`~/screenshots`); форматування SD;
- WiFi (ім'я пристрою, потужність), mDNS (`<ім'я>.local`), синхронізація часу, SSH (оболонка, команди, SFTP/`scp`; пароль або ключ), telnet (типово вимкнений), FTP, веб-оновлення
  прошивки (OTA), консоль через USB-COM;
- користувачі й групи як у Linux (`root`, `nilka`, `mira`; `su`, `sudo`, `passwd`, `useradd`): вхід на екрані (автовхід або вибір із паролем), системні папки й дії — лише root,
  SSH/telnet/FTP/Web — вхід користувачем ОС (типовий пароль `nilka`);
- Lua 5.4: графіка (з поворотом/масштабом спрайтів), ввід, звук, HTTP(S), TCP-сокети, HTTP-сервер, MQTT,
  криптографія, UART; сумісність зі скриптами KeiraOS;
- пакетний менеджер `pkg` з репозиторіями; застосунки — у [nilka_pkgs](https://github.com/drronnie85/nilka_pkgs):
  Asteroids, «Кратери» (карта OSM, тап — вибух і вічна воронка), «Клімат» (кондиціонери Home Assistant через MQTT),
  GPS-трекер, «Кіт-барабанщик», Lua Commander (`lc`) — `pkg install NAME`;
- Lua-застосунки з маніфестом у коментарях (`-- @name`, `@icon`, `@config` — налаштування з інтерфейсу) і перекладами
  (`_("Score: %d", n)`, `lang/uk.lua` поруч зі скриптом; англійська — за замовчуванням);
- пакети: zip з `install.lua` (хуки install/upgrade/remove, ярлики, сервіси, версії, залежності) — `pkg install`,
  Settings -> Застосунки -> Пакети (репозиторії, оновлення, залежності, вимоги до заліза); облік файлів у `/var/lib/pkg`; збирання — `tools/mkpkg.py` (приклад `packages/hello`);
- заставка при завантаженні — `/flash/boot.gif` (з `data/boot.gif`; немає файлу — без заставки);
- керування: Back — свайп згори донизу / B, на корінь — знизу догори / C, налаштування — справа наліво / D,
  меню — довгий тап / Start;
- консоль як у Linux: конвеєри `|`, `&&` `||` `;` `&`, перенаправлення (`2>&1`, `/dev/null`), `$?`, змінні, `PATH` (`/usr/bin`, `~/bin`), alias, `~`, `cd -`, pushd/popd, `!!`/`!$`, ^R, `PS1`, `set -e/-x/-u`, `trap`,
  `local`, `expr`,
  `~/.profile`; `grep sort uniq cut tr tee xargs find tail -f`; процеси (`ps top jobs kill killall`), `service`, `cron`;
  `/proc`; `wget curl ping nslookup nc date`; `dmesg`, журнали й звіт про падіння в `/var/log`, `/tmp`;
- налаштування як в Android: Мережа, Пристрої, Екран, Звук, Застосунки, Користувачі
  та безпека, Система (мова, дата й час / часовий пояс, сховище, ім'я пристрою, журнал і звіт про збій, скидання), Про пристрій;
- статусбар (годинник, WiFi, батарея, пам'ять), сповіщення, українська й англійська мови;
- SD-картка як USB-флешка, Bluetooth-колонка (Knob, через співпроцесор).

## Документація

- [Lua API](docs/lua/README.md)
- [Консоль: команди](docs/shell.md)
- [Залізо](docs/hardware.md)
- [Модуль розширення (extbridge): протокол](docs/ext-protocol.md)
- [Бібліотеки, натхнення, подяки](docs/credits.md)

## Збірка

PlatformIO (pioarduino, Arduino-ESP32 3.x):

```
pio run -e knob -t upload      # Knob
pio run -e lilka -t upload     # Лілка
pio run -e lilka_enc -t upload # Лілка з енкодером і екраном 320x240
pio run -e headless -t upload  # без екрана (голий ESP32-S3): оболонка, мережа, Lua, сервіси
pio run -e knob -t uploadfs    # data/ -> /flash (перезаписує весь розділ)
```

Версія — `РРРР.ММ.ДД.N`: дата збірки і наскрізний номер (`tools/build_number.txt`).

ПК-симулятор (Windows, MSVC): `powershell -File sim/run.ps1 [knob|lilka|lilka_enc|both]`.

## Ліцензія

[GPL-3.0-or-later](LICENSE). Сторонні компоненти — див. [docs/credits.md](docs/credits.md).
