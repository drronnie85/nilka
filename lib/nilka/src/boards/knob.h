#pragma once
// JC3636K518CN (клон Waveshare ESP32-S3-Knob-Touch-LCD-1.8). Піни — з вендорського pincfg.h

#define NILKA_BOARD_NAME "knob"
#define NILKA_BOARD_TITLE "JC3636K518"

// Дисплей ST77916, QSPI, 360x360, круглий
#define NILKA_HAS_DISPLAY     1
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
// Повороти 0..3 (x90° за годинниковою): MADCTL
#define NILKA_LCD_MADCTL_ROT  {0x00, 0x60, 0xC0, 0xA0}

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

// TF-картка: SDMMC 4-bit (схеми V1 і V2 однакові; зовнішні pull-up 10K)
#define NILKA_SD_MMC  1
#define NILKA_SD_CLK  4
#define NILKA_SD_CMD  3
#define NILKA_SD_D0   5
#define NILKA_SD_D1   6
#define NILKA_SD_D2   42
#define NILKA_SD_D3   2

// Батарея: BATT_ADC = GPIO1, дільник 10k/10k від лінії «5V» (батарея або USB) -> V = Vadc * 2.
// Понад ~4.4 В — живлення від USB.
#define NILKA_BATTERY_PIN 1
#define NILKA_BATTERY_MUL 2
#define NILKA_BATTERY_DIV 1

// Звук: I2S -> ЦАП PCM5100 (вихід на навушники). Джерело ЦАП обирає перемикач CH445P (GPIO0): ESP32-S3 або
// співпроцесор ESP32. Рівень 1 — S3 (перевірено: на 0 у навушниках тиша). XSMT (mute ЦАП) — на співпроцесорі (IO32),
// але звук іде і з заводською прошивкою співпроцесора.
// Вимкнути: -DNILKA_HAS_AUDIO=0
#ifndef NILKA_HAS_AUDIO
#define NILKA_HAS_AUDIO 1
#endif
#define NILKA_I2S_BCLK 39
#define NILKA_I2S_LRCK 40
#define NILKA_I2S_DOUT 41
#define NILKA_AUDIO_SEL_PIN 0
#ifndef NILKA_AUDIO_SEL_LEVEL
#define NILKA_AUDIO_SEL_LEVEL 1
#endif

// Баззера немає — емулюється через звук
#ifndef NILKA_HAS_BUZZER
#define NILKA_HAS_BUZZER 0
#endif

// Вібромотор: DRV2605L на I2C тачу (адреса 0x5A). LRA; автокалібрування не проходить (див. vibro_esp.cpp)
#ifndef NILKA_HAS_VIBRO
#define NILKA_HAS_VIBRO 1
#endif
#define NILKA_VIBRO_SDA NILKA_TOUCH_SDA
#define NILKA_VIBRO_SCL NILKA_TOUCH_SCL
#define NILKA_VIBRO_LRA_HZ 205 // LRA без зворотного зв'язку (калібрування не проходить); підібрано на дотик

// BT-колонка через співпроцесор ESP32 з прошивкою btbridge/ (UART: S3 GPIO38 -> ESP32 IO18, GPIO48 <- IO23).
// Із заводською прошивкою співпроцесора міст просто не озветься (btaudio::available() == false).
#ifndef NILKA_HAS_BTAUDIO
#define NILKA_HAS_BTAUDIO 1
#endif
#define NILKA_BTLINK_TX 38
// Статусбар: значок модуля розширення (extbridge по ESP-NOW) — на Knob інших пінів немає
#ifndef NILKA_STATUSBAR_EXT
#define NILKA_STATUSBAR_EXT 1
#endif
#define NILKA_BTLINK_RX 48
#define NILKA_BTLINK_BAUD 3000000

// Мікрофон PDM: CLK 45, DATA 46 (поки не використовується)
