#pragma once
// M5Stack Cardputer Adv (Stamp-S3A: ESP32-S3FN8, 8 МБ flash, без PSRAM — лише NILKA_LITE). Піни — docs.m5stack.com і код
// M5GFX / M5Unified / M5Cardputer (docs/dev/16-cardputer.md).

#define NILKA_BOARD_NAME "cardputer_adv"
#define NILKA_BOARD_TITLE "Cardputer Adv"

// Дисплей ST7789V2, SPI, панель 135x240 посеред пам'яті 240x320 (зсув 52, 40), у ландшафті 240x135
#define NILKA_HAS_DISPLAY    1
#define NILKA_DISPLAY_ST7789 1
#define NILKA_DISPLAY_WIDTH  240
#define NILKA_DISPLAY_HEIGHT 135
#define NILKA_DISPLAY_ROUND  0

#define NILKA_LCD_SCK        36
#define NILKA_LCD_MOSI       35
#define NILKA_LCD_MISO       -1
#define NILKA_LCD_CS         37
#define NILKA_LCD_DC         34
#define NILKA_LCD_RST        33
#define NILKA_LCD_BL         38 // спільна з живленням RGB-світлодіода
// Як у M5GFX. На 5 кГц підсвітка світить лише при 100 %: з 85 % екран був зовсім чорний
#define NILKA_LCD_BL_HZ      256
#define NILKA_LCD_BL_MIN     64
#define NILKA_LCD_FREQ_HZ    (40 * 1000 * 1000)
#define NILKA_LCD_SPI_MODE   0
// Повороти 0..3 (x90° за годинниковою). Поворот 0 — MX | MV; панель несиметрична: 52 зліва, 53 справа
#define NILKA_LCD_MADCTL_ROT {0x60, 0xC0, 0xA0, 0x00}
#define NILKA_LCD_XOFF_ROT   {40, 53, 40, 52}
#define NILKA_LCD_YOFF_ROT   {53, 40, 52, 40}
#define NILKA_LCD_INVERT     1

// Ввід: лише клавіатура TCA8418 (tca8418_kbd.cpp)
#define NILKA_HAS_KEYS       0
#define NILKA_HAS_ENCODER    0
#define NILKA_HAS_TOUCH      0
#define NILKA_HAS_TCA8418    1
#define NILKA_TCA8418_ADDR   0x34
#define NILKA_I2C_SDA        8 // спільна з кодеком ES8311 (0x18) і датчиком руху BMI270
#define NILKA_I2C_SCL        9

// SD-картка: своя шина SPI (SPI3), не дисплея
#define NILKA_SD_SPI         1
#define NILKA_SDCARD_CS      12
#define NILKA_SD_SCK         40
#define NILKA_SD_MOSI        14
#define NILKA_SD_MISO        39

// UART для застосунків (Lua serial) — Grove: G1, G2
#define NILKA_EXT_UART_RX    1
#define NILKA_EXT_UART_TX    2

// Власні піни для застосунків (ext): ІЧ-світлодіод, Grove (G1, G2) і вільні контакти гнізда Cap. Решта Cap — шина картки
// (G14 G39 G40) та I2C клавіатури (G8 G9). Другого SPI немає: SPI3 — картка, SPI2 — екран
#define NILKA_EXT_PINS                                                                                             \
    {{44, 10, "IR"}, {1, 15, "G1"}, {2, 15, "G2"}, {3, 31, "G3"}, {4, 15, "G4"}, {5, 15, "G5"}, {6, 15, "G6"},     \
     {13, 11, "G13"}, {15, 11, "G15"}}

// Батарея: дільник 1:2
#define NILKA_BATTERY_PIN    10
#define NILKA_BATTERY_MUL    2
#define NILKA_BATTERY_DIV    1

// Звук: кодек ES8311 (I2C) -> підсилювач NS4150B з динаміком або навушники; мікрофон — через нього ж
#ifndef NILKA_HAS_AUDIO
#define NILKA_HAS_AUDIO 1
#endif
#define NILKA_ES8311_ADDR 0x18
#define NILKA_I2S_BCLK 41
#define NILKA_I2S_LRCK 43
#define NILKA_I2S_DOUT 42
#ifndef NILKA_HAS_MIC
#define NILKA_HAS_MIC 1
#endif
#define NILKA_MIC_ES8311 1 // такт спільний з динаміком: або слухає, або звучить
#define NILKA_I2S_DIN 46
#define NILKA_MIC_GAIN 18 // решту (24 дБ) підсилює кодек

// Датчик руху BMI270 — та сама I2C
#define NILKA_HAS_IMU 1
#define NILKA_BMI270_ADDR 0x69
