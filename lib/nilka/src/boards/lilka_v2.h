#pragma once
// Лілка v2 (ESP32-S3). Піни — з lilka-sdk config.h (LILKA_VERSION == 2)

#define NILKA_BOARD_NAME "lilka_v2"
#define NILKA_BOARD_TITLE "Lilka v2"

// Дисплей ST7789, SPI, панель 240x280 (IPS), у ландшафті 280x240
#define NILKA_HAS_DISPLAY    1
#define NILKA_DISPLAY_ST7789 1
#define NILKA_DISPLAY_WIDTH  280
#define NILKA_DISPLAY_HEIGHT 240
#define NILKA_DISPLAY_ROUND  0
#define NILKA_DISPLAY_CORNER 40 // радіус скруглених кутів панелі, px (статусбар відступає)

#define NILKA_LCD_SCK        18
#define NILKA_LCD_MOSI       17
#define NILKA_LCD_MISO       8 // спільна шина з SD-карткою
#define NILKA_LCD_CS         7
#define NILKA_LCD_DC         15
#define NILKA_LCD_RST        -1
#define NILKA_LCD_BL         -1 // підсвітка не керується
// Живлення периферії (дисплей тощо): 1 — увімкнено, 0 — сон (LILKA_SLEEP у lilka-sdk)
#define NILKA_POWER_EN       46
#define NILKA_POWER_AUDIO    1 // той самий вимикач живить і звук: без екрана звуку немає
#define NILKA_LCD_FREQ_HZ    (80 * 1000 * 1000)
#define NILKA_LCD_SPI_MODE   3
// Повороти 0..3 (x90°): MADCTL і зсув видимої частини панелі в пам'яті контролера (240x320, зсув 20 рядків —
// у ландшафті по X). Поворот 0 — MY | MV (= rotation 3 в Arduino_GFX), далі за годинниковою.
#define NILKA_LCD_MADCTL_ROT {0xA0, 0x00, 0x60, 0xC0}
#define NILKA_LCD_XOFF_ROT   {20, 0, 20, 0}
#define NILKA_LCD_YOFF_ROT   {0, 20, 0, 20}
#define NILKA_LCD_INVERT 1 // IPS: кольори правильні з INVON

// Ввід: тільки кнопки (натиснута = LOW)
#define NILKA_HAS_KEYS    1
#define NILKA_HAS_ENCODER 0
#define NILKA_HAS_TOUCH   0
//                      up  down left right A  B  C   D  select start
#define NILKA_KEY_PINS  {38, 41, 39, 40, 5, 6, 10, 9, 0, 4}

// SD-картка: SPI на спільній з дисплеєм шині (SPI2)
#define NILKA_SD_SPI    1
#define NILKA_SDCARD_CS 16

// UART для застосунків (Lua serial) — роз'єм розширення: RX = P4, TX = P3 (як у Keira)
#define NILKA_EXT_UART_RX 47
#define NILKA_EXT_UART_TX 48

// Роз'єм розширення як піни nilka::ext ({GPIO, можливості extp::CAP_*, підпис}): 11 = вхід|вихід|ШІМ, 15 = ще й АЦП.
// P6-P8 — ADC2: АЦП лише з вимкненим WiFi (і без модуля ESP-NOW).
#define NILKA_EXT_PINS {{48, 11, "P3"}, {47, 11, "P4"}, {21, 11, "P5"}, {14, 15, "P6"}, {13, 15, "P7"}, {12, 15, "P8"}}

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
