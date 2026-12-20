// ESP32-C3 SuperMini — універсальний модуль: усі піни плати на штирях.
// Синій світлодіод GPIO8 світить нулем; це ще й пін "LED": без хоста — стан модуля, з хостом — керує хост.
// АЦП — лише ADC1 (GPIO0-4): ADC2 зайнятий WiFi. 18/19 — USB.
#pragma once

#define EXT_CHIP   "esp32c3"
#define I2C_BUSES  1
#define SPI_BUSES  1
#define UART_PORTS 2 // UART0 (консоль — USB, тож вільний), UART1
#define STATUS_LED 8
constexpr int BOOT_BUTTON = 9;

constexpr PinInfo PINS[] = {
    {0, IO | CAP_ADC},
    {1, IO | CAP_ADC},
    {2, IO | CAP_ADC | CAP_STRAP},
    {3, IO | CAP_ADC},
    {4, IO | CAP_ADC},
    {5, IO},
    {6, IO},
    {7, IO},
    {10, IO},
    {20, IO},
    {21, IO},
};
