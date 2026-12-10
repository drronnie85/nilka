#pragma once
// Лілка v2 (ESP32-S3). Піни — з lilka-sdk config.h (LILKA_VERSION == 2)

#define NILKA_BOARD_NAME "lilka_v2"
#define NILKA_BOARD_TITLE "Lilka v2"

// Дисплей ST7789, SPI, панель 240x280 (IPS), у ландшафті 280x240
#define NILKA_DISPLAY_ST7789 1
#define NILKA_DISPLAY_WIDTH  280
#define NILKA_DISPLAY_HEIGHT 240
#define NILKA_DISPLAY_ROUND  0

#define NILKA_LCD_SCK        18
#define NILKA_LCD_MOSI       17
#define NILKA_LCD_MISO       8 // спільна шина з SD-карткою
#define NILKA_LCD_CS         7
#define NILKA_LCD_DC         15
#define NILKA_LCD_RST        -1
#define NILKA_LCD_BL         -1 // підсвітка не керується
#define NILKA_LCD_FREQ_HZ    (80 * 1000 * 1000)
#define NILKA_LCD_SPI_MODE   3
// Видима частина панелі в пам'яті контролера (240x320): зсув 20 рядків, у ландшафті — по X
#define NILKA_LCD_X_OFFSET 20
#define NILKA_LCD_Y_OFFSET 0
// MADCTL: MY | MV (= rotation 3 в Arduino_GFX)
#define NILKA_LCD_MADCTL 0xA0

// Ввід: тільки кнопки (натиснута = LOW)
#define NILKA_HAS_KEYS    1
#define NILKA_HAS_ENCODER 0
#define NILKA_HAS_TOUCH   0
//                      up  down left right A  B  C   D  select start
#define NILKA_KEY_PINS  {38, 41, 39, 40, 5, 6, 10, 9, 0, 4}

// SD-картка: SPI на спільній з дисплеєм шині (SPI2)
#define NILKA_SD_SPI    1
#define NILKA_SDCARD_CS 16

// Батарея: ADC через дільник 33k/100k -> Vbat = Vadc * 133 / 100
#define NILKA_BATTERY_PIN 3
#define NILKA_BATTERY_MUL 133
#define NILKA_BATTERY_DIV 100

// Звук: I2S -> підсилювач з динаміком
#ifndef NILKA_HAS_AUDIO
#define NILKA_HAS_AUDIO 1
#endif
#define NILKA_I2S_BCLK 42
#define NILKA_I2S_LRCK 1
#define NILKA_I2S_DOUT 2

// П'єзобаззер (LEDC)
#ifndef NILKA_HAS_BUZZER
#define NILKA_HAS_BUZZER 1
#endif
#define NILKA_BUZZER_PIN 11
