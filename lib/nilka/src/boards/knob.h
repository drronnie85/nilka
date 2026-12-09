#pragma once
// JC3636K518CN (клон Waveshare ESP32-S3-Knob-Touch-LCD-1.8). Піни — з вендорського pincfg.h

#define NILKA_BOARD_NAME "knob"

// Дисплей ST77916, QSPI, 360x360, круглий
#define NILKA_DISPLAY_ST77916 1
#define NILKA_DISPLAY_WIDTH   360
#define NILKA_DISPLAY_HEIGHT  360
#define NILKA_DISPLAY_ROUND   1

#define NILKA_LCD_CS          14
#define NILKA_LCD_SCK         13
#define NILKA_LCD_D0          15
#define NILKA_LCD_D1          16
#define NILKA_LCD_D2          17
#define NILKA_LCD_D3          18
#define NILKA_LCD_RST         21
#define NILKA_LCD_BL          47
#define NILKA_LCD_FREQ_HZ     (50 * 1000 * 1000)

// Ввід
#define NILKA_HAS_KEYS    0
#define NILKA_HAS_ENCODER 1
#define NILKA_HAS_TOUCH   1

// Touch CST816, I2C
#define NILKA_TOUCH_SDA  11
#define NILKA_TOUCH_SCL  12
#define NILKA_TOUCH_INT  9
#define NILKA_TOUCH_RST  10
#define NILKA_TOUCH_ADDR 0x15

// Енкодер-«bidi switch» (кнопки немає)
#define NILKA_ENC_A 8
#define NILKA_ENC_B 7
// Скільки імпульсів на один «клац». Якщо клац дає 2 кроки — постав 2.
#ifndef NILKA_ENC_STEPS_PER_DETENT
#define NILKA_ENC_STEPS_PER_DETENT 1
#endif
