// Вибір плати модуля (прапорець — з env у platformio.ini). Кожна плата — свій файл у boards/:
//   EXT_CHIP, BOOT_BUTTON, STATUS_LED (+ STATUS_LED_RGB для WS2812), I2C_BUSES, SPI_BUSES, UART_PORTS, PINS.
// Номер піна в протоколі = номер GPIO. У PINS — лише те, що виведено назовні: без USB, flash/PSRAM і кнопки BOOT.
#pragma once

#include <cstdint>

#include "extproto.h"

using extp::CAP_ADC;
using extp::CAP_STRAP;
using extp::PinInfo;
constexpr uint8_t IO = extp::CAP_IN | extp::CAP_OUT | extp::CAP_PWM;

#if defined(EXT_BOARD_C3_GENERIC)
#include "boards/c3_generic.h"
#elif defined(EXT_BOARD_S3_CARDPUTERADV)
#include "boards/s3_cardputeradv.h"
#else
#error "extbridge: не вибрано плату (EXT_BOARD_*)"
#endif

constexpr int PIN_COUNT = sizeof(PINS) / sizeof(PINS[0]);
