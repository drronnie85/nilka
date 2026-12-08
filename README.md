# nilka

Прошивка в стилі Lilka/KeiraOS для JC3636K518 (клон Waveshare ESP32-S3-Knob-Touch-LCD-1.8), на LVGL 9.

## Структура
- `lib/nilka` — SDK, апаратний шар без LVGL (аналог lilka SDK): display (ST77916 QSPI через esp_lcd), backlight, touch (CST816), encoder.
- `src/system` — ядро ОС (аналог keira/): `ui` — LVGL-порт, власний task + м'ютекс (`ui::Lock`).
- `src/apps` — застосунки. Зараз `hello` — тест-екран.

## Крок 1 — bring-up
Дуга + число: енкодер крутить значення, дугу можна тягнути пальцем, внизу координати дотику.
Якщо один клац енкодера дає 2 (або 0.5) кроки — змінити `NILKA_ENC_STEPS_PER_DETENT` у `lib/nilka/src/config.h`
або через `build_flags = -DNILKA_ENC_STEPS_PER_DETENT=2`.
