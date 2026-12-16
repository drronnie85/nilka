// Піни модуля за чипом. Номер піна в протоколі = номер GPIO.
// Виключено: USB (C3 18/19, S3 19/20), flash/PSRAM, кнопка BOOT (сполучення), світлодіод стану.
#pragma once

#include <cstdint>
#include <sdkconfig.h>

#include "extproto.h"

using extp::CAP_ADC;
using extp::CAP_STRAP;
using extp::PinInfo;
constexpr uint8_t IO = extp::CAP_IN | extp::CAP_OUT | extp::CAP_PWM;

#if CONFIG_IDF_TARGET_ESP32C3
// ESP32-C3 SuperMini: синій світлодіод GPIO8 (світить нулем) — пін "LED": поки хост на зв'язку, він його, інакше — стан модуля.
// BOOT — GPIO9. АЦП — лише ADC1 (GPIO0-4): ADC2 зайнятий WiFi.
#define EXT_CHIP "esp32c3"
constexpr int BOOT_BUTTON = 9;
#ifndef STATUS_LED
#define STATUS_LED 8
#define STATUS_LED_INVERTED 1
#endif
constexpr PinInfo PINS[] = {
    {0, IO | CAP_ADC}, {1, IO | CAP_ADC}, {2, IO | CAP_ADC | CAP_STRAP}, {3, IO | CAP_ADC}, {4, IO | CAP_ADC},
    {5, IO}, {6, IO}, {7, IO}, {8, IO, "LED"}, {10, IO}, {20, IO}, {21, IO},
};
constexpr int I2C_BUSES = 1;
constexpr int UART_PORTS = 2; // UART0 (консоль — USB, тож вільний), UART1

#elif CONFIG_IDF_TARGET_ESP32S3
// ESP32-S3 SuperMini / DevKitC-1: RGB-світлодіод GPIO48 (DevKitC v1.1 — 38: -DSTATUS_LED=38), BOOT — GPIO0.
// 26-37 — flash/PSRAM (OPI), АЦП — ADC1 (GPIO1-10).
// Waveshare S3-Zero (EXT_BOARD_S3_ZERO): RGB — GPIO21; 46-48 не виведені.
#define EXT_CHIP "esp32s3"
constexpr int BOOT_BUTTON = 0;
#ifndef STATUS_LED
#ifdef EXT_BOARD_S3_ZERO
#define STATUS_LED 21
#else
#define STATUS_LED 48
#endif
#define STATUS_LED_RGB 1
#endif
constexpr PinInfo PINS[] = {
    {1, IO | CAP_ADC}, {2, IO | CAP_ADC}, {3, IO | CAP_ADC | CAP_STRAP}, {4, IO | CAP_ADC}, {5, IO | CAP_ADC},
    {6, IO | CAP_ADC}, {7, IO | CAP_ADC}, {8, IO | CAP_ADC}, {9, IO | CAP_ADC}, {10, IO | CAP_ADC},
    {11, IO}, {12, IO}, {13, IO}, {14, IO}, {15, IO}, {16, IO}, {17, IO}, {18, IO},
    {38, IO}, {39, IO}, {40, IO}, {41, IO}, {42, IO}, {43, IO}, {44, IO}, {45, IO | CAP_STRAP},
#ifndef EXT_BOARD_S3_ZERO
    {21, IO}, {46, IO | CAP_STRAP}, {47, IO},
#endif
};
constexpr int I2C_BUSES = 2;
constexpr int UART_PORTS = 3;

#else
#error "extbridge: лише ESP32-C3 або ESP32-S3"
#endif

constexpr int PIN_COUNT = sizeof(PINS) / sizeof(PINS[0]);
