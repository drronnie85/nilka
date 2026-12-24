#pragma once
// LilyGO T-Deck Plus (ESP32-S3FN16R8). Піни — з utilities.h (github.com/Xinyuan-LilyGO/T-Deck), решта звірена з
// Meshtastic (variants/esp32s3/t-deck) і Zephyr (boards/lilygo/t_deck). На залізі НЕ перевірено.

#define NILKA_BOARD_NAME "tdeck"
#define NILKA_BOARD_TITLE "T-Deck Plus"

// Дисплей ST7789, SPI, 240x320 на всю пам'ять контролера, у ландшафті 320x240
#define NILKA_HAS_DISPLAY    1
#define NILKA_DISPLAY_ST7789 1
#define NILKA_DISPLAY_WIDTH  320
#define NILKA_DISPLAY_HEIGHT 240
#define NILKA_DISPLAY_ROUND  0

#define NILKA_LCD_SCK        40
#define NILKA_LCD_MOSI       41
#define NILKA_LCD_MISO       38 // шина спільна з SD і LoRa
#define NILKA_LCD_CS         12
#define NILKA_LCD_DC         11
#define NILKA_LCD_RST        -1
#define NILKA_LCD_FREQ_HZ    (40 * 1000 * 1000)
#define NILKA_LCD_SPI_MODE   0
// Повороти 0..3 (x90° за годинниковою). Поворот 0 — MX | MV
#define NILKA_LCD_MADCTL_ROT {0x60, 0xC0, 0xA0, 0x00}
#define NILKA_LCD_XOFF_ROT   {0, 0, 0, 0}
#define NILKA_LCD_YOFF_ROT   {0, 0, 0, 0}
#define NILKA_LCD_INVERT     1

// Підсвітка: драйвер з 16 рівнями, рівень задають імпульси на піні, не ШІМ (backlight.cpp)
#define NILKA_LCD_BL         42
#define NILKA_LCD_BL_STEPS   16

// Живлення всієї периферії: екран, тач, клавіатура, SD, LoRa, звук. Тому з екраном не вимикається
#define NILKA_POWER_EN       10
#define NILKA_POWER_SHARED   1

// Ввід: тач, клавіатура й трекбол (кнопок Лілки й енкодера немає)
#define NILKA_HAS_KEYS       0
#define NILKA_HAS_ENCODER    0
#define NILKA_HAS_TOUCH      1
#define NILKA_HAS_TDECK_KBD  1
#define NILKA_HAS_TRACKBALL  1

// Тач GT911 (I2C, спільна шина з клавіатурою й мікрофоном). Скидання не виведено
#define NILKA_TOUCH_GT911    1
#define NILKA_TOUCH_SDA      18
#define NILKA_TOUCH_SCL      8
#define NILKA_TOUCH_INT      16
#define NILKA_TOUCH_FREQ_HZ  100000 // контролер клавіатури — веденик на 100 кГц

// Клавіатура: ESP32-C3 на тій самій шині (tdeck_kbd.cpp)
#define NILKA_TDECK_KBD_ADDR 0x55

// Трекбол: датчики Холла, імпульси в LOW; натискання — GPIO0 (BOOT)
#define NILKA_BALL_UP        3
#define NILKA_BALL_DOWN      15
#define NILKA_BALL_LEFT      1
#define NILKA_BALL_RIGHT     2
#define NILKA_BALL_BTN       0
#ifndef NILKA_BALL_PULSES
#define NILKA_BALL_PULSES    2 // імпульсів на один крок; підібрати на пристрої
#endif

// SD-картка: SPI на шині дисплея
#define NILKA_SD_SPI         1
#define NILKA_SDCARD_CS      39

// LoRa SX1262 (433 МГц), шина дисплея. Драйвер — Lua (пакет sx1262) через NILKA_EXT_PINS нижче. TCXO на DIO3, 1.8 В; DIO2 — перемикач антени
#define NILKA_LORA_CS        9
#define NILKA_LORA_BUSY      13
#define NILKA_LORA_RST       17
#define NILKA_LORA_DIO1      45

// Інші пристрої шини дисплея: їхні CS — у HIGH, перш ніж нею піде перша передача
#define NILKA_LCD_IDLE_CS    {NILKA_SDCARD_CS, NILKA_LORA_CS}

// Власні піни nilka::ext: назовні нічого не виведено, але через них Lua дістається радіо й GPS тим самим API, що й до
// модуля розширення. 3 — вхід|вихід, 32 — спільна шина (окремо недоступний), 64 — у спокої підтягнутий (CS)
#define NILKA_EXT_PINS                                                                                    \
    {{NILKA_LCD_SCK, 32, "LORA_SCK"},   {NILKA_LCD_MISO, 32, "LORA_MISO"}, {NILKA_LCD_MOSI, 32, "LORA_MOSI"}, \
     {NILKA_LORA_CS, 3 | 64, "LORA_CS"}, {NILKA_LORA_BUSY, 1, "LORA_BUSY"}, {NILKA_LORA_RST, 3 | 64, "LORA_RST"}, \
     {NILKA_LORA_DIO1, 1, "LORA_DIO1"},  {NILKA_EXT_UART_RX, 3, "GPS_RX"},  {NILKA_EXT_UART_TX, 3, "GPS_TX"}}
#define NILKA_EXT_SHARED_SPI 1 // LORA_SCK/MISO/MOSI — шина дисплея

// GPS u-blox MIA-M10Q — там, де в T-Deck роз'єм Grove: Lua serial без пінів відкриває саме його (NMEA, 38400; інколи 9600)
#define NILKA_EXT_UART_RX    44
#define NILKA_EXT_UART_TX    43

// Батарея: дільник 100k/100k
#define NILKA_BATTERY_PIN    4
#define NILKA_BATTERY_MUL    2
#define NILKA_BATTERY_DIV    1

// Звук: I2S -> підсилювач з динаміком
#ifndef NILKA_HAS_AUDIO
#define NILKA_HAS_AUDIO      1
#endif
#define NILKA_I2S_BCLK       7
#define NILKA_I2S_LRCK       5
#define NILKA_I2S_DOUT       6

// Мікрофони — через АЦП ES7210 (I2C + I2S: MCLK48 LRCK21 SCK47 DIN14); nilka::mic уміє лише PDM, тож поки вимкнено
