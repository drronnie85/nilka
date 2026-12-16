#pragma once
// Лілка v2 з енкодером замість кнопок (LILKA_ENCODER у lilka-sdk) і більшим екраном. Без звуку. Решта — як у Лілки v2.

// Звуку немає зовсім: ні динаміка, ні баззера, ні вібро (до lilka_v2.h — там #ifndef)
#define NILKA_HAS_AUDIO  0
#define NILKA_HAS_BUZZER 0
#define NILKA_HAS_VIBRO  0
#include "lilka_v2.h"

#undef NILKA_BOARD_NAME
#undef NILKA_BOARD_TITLE
#define NILKA_BOARD_NAME "lilka_enc"
#define NILKA_BOARD_TITLE "Lilka v2 (encoder)"

// ST7789 240x320 на всю пам'ять контролера: без зсувів, у ландшафті 320x240, кути прямі
#undef NILKA_DISPLAY_WIDTH
#undef NILKA_DISPLAY_CORNER
#undef NILKA_LCD_XOFF_ROT
#undef NILKA_LCD_YOFF_ROT
#undef NILKA_LCD_INVERT
#define NILKA_DISPLAY_WIDTH  320
#define NILKA_DISPLAY_CORNER 0
#define NILKA_LCD_XOFF_ROT   {0, 0, 0, 0}
#define NILKA_LCD_YOFF_ROT   {0, 0, 0, 0}
#define NILKA_LCD_INVERT     0 // ця панель — без інверсії

// Ввід: квадратурний енкодер з кнопкою на пінах кнопок B, A і Start. Кнопка: клік — A, утримання — B,
// натиснути й крутити — стрілки ← → (input.cpp)
#undef NILKA_HAS_KEYS
#undef NILKA_KEY_PINS
#undef NILKA_HAS_ENCODER
#define NILKA_HAS_KEYS           0
#define NILKA_HAS_ENCODER        1
#define NILKA_ENC_QUADRATURE     1
#define NILKA_ENC_A              6
#define NILKA_ENC_B              5
#define NILKA_ENC_BTN            4
#define NILKA_ENC_STEPS_PER_DETENT 1
