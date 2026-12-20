# Дисплей, екран, поворот

> Витяг з `CLAUDE.md` -> «Архітектура». Карта всіх тем — [README](README.md). Перехресні
> посилання «вище/нижче» можуть вести в інший файл теми.

- `lib/nilka` — SDK, апаратний шар БЕЗ LVGL (як lilka SDK): `nilka::display` — один інтерфейс, драйвер за платою
  через esp_lcd panel_io: `display_st77916.cpp` (QSPI, init з `st77916_init.inc`) або `display_st7789.cpp`
  (SPI+DC, MADCTL/офсет з boards/*.h); `backlight` (заглушка, якщо `NILKA_LCD_BL < 0`);
  touch/encoder компілюються лише при `NILKA_HAS_TOUCH/ENCODER`; `touch` (CST816, автосон вимкнено), `encoder`
  (НЕ квадратурний, а «bidi switch» як у вендора: A імпульсить за год., B — проти; опитування esp_timer 1 мс
  з антидребезгом, `NILKA_ENC_STEPS_PER_DETENT`).
- Поворот екрана: `display.setRotation(0..3)` — апаратно (MADCTL; таблиці `NILKA_LCD_MADCTL_ROT`/`XOFF`/`YOFF` у boards/*.h),
  тач — `touchToLogical` у input; width/height міняються на 90/270. `ui::setRotation` (prefs "display"/"rot", читається в
  nilka::begin до display.begin), наживо: прямокутний на 90/270 — lv_display_set_resolution + refreshScreen +
  AppManager::relayout + statusbar::resize (меню — у відсотках; поворот робиться з налаштувань, тож у стеку лише меню). Settings → Display → Rotation. sim — поворот у drawBitmap.
- `lib/nilka/src/usb_stubs_esp.inc` — порожні драйвери класів TinyUSB (audio, video, hid, midi, net, vendor, dfu) і host: таблиця
  в usbd.c тягнула всі разом зі статичними буферами. Об'єкта `USB` Arduino немає (його конструктор створював таск при старті) —
  usbdrive кличе `tinyusb_init` сам. Knob (12.2026): старт 240 -> 268 КБ, у спокої 85 -> ~115 КБ, блок 44 -> ~70 КБ.
- `nilka::usbdrive` — SD як USB-флешка (TinyUSB MSC через USBMSC Arduino поверх `fs::sdRawOpen/sdRead/sdWrite`), Files -> SD card (довгий тап / Start — властивості) -> USB drive
  (`apps/usbdrive`): COM-порт зникає, вихід — Back або «витягти» на ПК -> перезапуск. Лілка — працює; Knob — не перевірено.
