// Waveshare ESP32-S3-Zero — модуль для M5Stack: гніздо Cap (Cardputer, 2x7) і Grove. Плата й корпус — hardware/s3-cap-module.
// У переліку — лише те, що виведено на ці два роз'єми. RGB-світлодіод GPIO21 — тільки стан модуля.
// АЦП — ADC1 (GPIO1-10).
#pragma once

#define EXT_CHIP       "esp32s3"
#define I2C_BUSES      2
#define SPI_BUSES      2
#define UART_PORTS     3
#define STATUS_LED     21
#define STATUS_LED_RGB 1
constexpr int BOOT_BUTTON = 0;

constexpr PinInfo PINS[] = {
    {1, IO | CAP_ADC}, // Cap 3  INT   (Cardputer G4)
    {2, IO | CAP_ADC}, // Cap 5  BUSY  (G6)
    {3, IO | CAP_ADC | CAP_STRAP}, // Cap 7  SCK   (G40)
    {4, IO | CAP_ADC}, // Cap 9  MOSI  (G14)
    {5, IO | CAP_ADC}, // Cap 11 MISO  (G39)
    {6, IO | CAP_ADC}, // Cap 13 CS    (G5)
    {7, IO | CAP_ADC}, // Grove  SCL   (жовтий)
    {8, IO | CAP_ADC}, // Grove  SDA   (білий)
    {9, IO | CAP_ADC}, // Cap 10 SCL   (G9)
    {10, IO | CAP_ADC}, // Cap 8  SDA   (G8)
    {11, IO}, // Cap 14       (G15)
    {12, IO}, // Cap 12       (G13)
    {13, IO}, // Cap 1  RESET (G3)
};
