#pragma once
// NILKA_LITE=1 — полегшена nilka для плат без PSRAM (docs/dev/16-cardputer.md): без Lua-віджетів статусбару, карток на столі,
// шпалер, заставки, BLE, BT-аудіо й модуля; менші журнал, буфери кадру й стеки.
#ifndef NILKA_LITE
#define NILKA_LITE 0
#endif
// Стек таска: звичайна плата (у PSRAM) / полегшена (внутрішня RAM; виміряне `ps -T` + запас)
#define NILKA_STACK(full, lite) (NILKA_LITE ? (lite) : (full))
#if NILKA_LITE
#define NILKA_HAS_BLEKBD 0
#define NILKA_HAS_BTAUDIO 0
#endif
// Вибір плати: -DNILKA_BOARD_KNOB, -DNILKA_BOARD_LILKA_V2, -DNILKA_BOARD_LILKA_ENC, -DNILKA_BOARD_TDECK, -DNILKA_BOARD_CARDPUTER_ADV або -DNILKA_BOARD_HEADLESS (див. platformio.ini).
// Кожна плата описує дисплей (NILKA_DISPLAY_*), піни і що є з вводу (NILKA_HAS_KEYS/ENCODER/TOUCH).

#if defined(NILKA_BOARD_LILKA_V2)
#include "boards/lilka_v2.h"
#elif defined(NILKA_BOARD_LILKA_ENC)
#include "boards/lilka_encoder.h"
#elif defined(NILKA_BOARD_KNOB)
#include "boards/knob.h"
#elif defined(NILKA_BOARD_TDECK)
#include "boards/tdeck.h"
#elif defined(NILKA_BOARD_CARDPUTER_ADV)
#if !NILKA_LITE
#error "Cardputer Adv не має PSRAM: потрібен -DNILKA_LITE=1"
#endif
#include "boards/cardputer_adv.h"
#elif defined(NILKA_BOARD_HEADLESS)
#include "boards/headless.h"
#else
#error "Плата не вибрана: додай -DNILKA_BOARD_KNOB, -DNILKA_BOARD_LILKA_V2, -DNILKA_BOARD_LILKA_ENC, -DNILKA_BOARD_TDECK або -DNILKA_BOARD_HEADLESS у build_flags"
#endif

// Чого плата не задала — того немає. Без NILKA_HAS_DISPLAY (headless) UI не збирається: лише оболонка,
// мережа, Lua, сервіси.
#ifndef NILKA_HAS_DISPLAY
#define NILKA_HAS_DISPLAY 0
#define NILKA_DISPLAY_WIDTH  0
#define NILKA_DISPLAY_HEIGHT 0
#endif
#ifndef NILKA_DISPLAY_ROUND
#define NILKA_DISPLAY_ROUND 0
#endif
#ifndef NILKA_LCD_BL
#define NILKA_LCD_BL -1 // підсвітка не керується / немає
#endif
#ifndef NILKA_LCD_BL_HZ
#define NILKA_LCD_BL_HZ 5000 // частота ШІМ підсвітки
#endif
#ifndef NILKA_LCD_BL_MIN
#define NILKA_LCD_BL_MIN 0 // найменше заповнення ШІМ (з 1023), від якого рахуємо відсотки
#endif
#ifndef NILKA_LCD_BL_STEPS
#define NILKA_LCD_BL_STEPS 0 // 0 — підсвітка ШІМ; N — драйвер з N рівнями, що рахує імпульси
#endif
#ifndef NILKA_POWER_SHARED
#define NILKA_POWER_SHARED 0 // 1 — NILKA_POWER_EN живить і ввід, і SD: разом з екраном не вимикати
#endif
#ifndef NILKA_HAS_KEYS
#define NILKA_HAS_KEYS 0
#endif
#ifndef NILKA_HAS_ENCODER
#define NILKA_HAS_ENCODER 0
#endif
#ifndef NILKA_ENC_BTN
#define NILKA_ENC_BTN -1 // кнопки в енкодері немає
#endif
#ifndef NILKA_ENC_QUADRATURE
#define NILKA_ENC_QUADRATURE 0 // 0 — «bidi switch» (Knob)
#endif
#ifndef NILKA_HAS_TOUCH
#define NILKA_HAS_TOUCH 0
#endif
#ifndef NILKA_TOUCH_GT911
#define NILKA_TOUCH_GT911 0 // 0 — CST816
#endif
// Низький екран (Cardputer, 135 px): менші шрифти й відступи в меню та діалогах
#define NILKA_DISPLAY_SMALL (NILKA_HAS_DISPLAY && NILKA_DISPLAY_HEIGHT < 200)
#ifndef NILKA_HAS_TCA8418
#define NILKA_HAS_TCA8418 0 // вбудована клавіатура Cardputer Adv
#endif
#ifndef NILKA_HAS_TDECK_KBD
#define NILKA_HAS_TDECK_KBD 0 // вбудована клавіатура T-Deck
#endif
#ifndef NILKA_EXT_SHARED_SPI
#define NILKA_EXT_SHARED_SPI 0 // 1 — ext дістається й до пристрою на шині дисплея (SPI2)
#endif
#ifndef NILKA_HAS_TRACKBALL
#define NILKA_HAS_TRACKBALL 0
#endif

// Звук, баззер, вібро — плата вмикає 1; -DNILKA_HAS_...=0 у build_flags вимикає
#ifndef NILKA_HAS_AUDIO
#define NILKA_HAS_AUDIO 0
#endif
#ifndef NILKA_HAS_BUZZER
#define NILKA_HAS_BUZZER 0
#endif
#ifndef NILKA_HAS_MIC
#define NILKA_HAS_MIC 0
#endif
#ifndef NILKA_HAS_IMU
#define NILKA_HAS_IMU 0
#endif
// Bluetooth-клавіатура (BLE — у самому ESP32-S3): усім, хто має екран. Пам'ять бере, лише коли ввімкнено в налаштуваннях
#ifndef NILKA_HAS_BLEKBD
#ifdef NILKA_HAS_DISPLAY
#define NILKA_HAS_BLEKBD NILKA_HAS_DISPLAY
#else
#define NILKA_HAS_BLEKBD 0
#endif
#endif
#ifndef NILKA_HAS_VIBRO
#define NILKA_HAS_VIBRO 0
#endif
#ifndef NILKA_HAS_BTAUDIO
#define NILKA_HAS_BTAUDIO 0
#endif
#ifndef NILKA_VIBRO_LRA_HZ
#define NILKA_VIBRO_LRA_HZ 205
#endif

#ifndef NILKA_BATTERY_PIN
#define NILKA_BATTERY_PIN -1 // батареї немає
#define NILKA_BATTERY_MUL 1
#define NILKA_BATTERY_DIV 1
#endif
