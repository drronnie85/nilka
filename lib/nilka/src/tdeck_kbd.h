#pragma once
// Вбудована клавіатура T-Deck (ESP32-C3 на I2C, 0x55) -> nilka::kbd. Потребує вже запущеної шини (touch.begin()).
namespace nilka {
namespace tdeckkbd {

void poll(); // таск вводу; клавіатуру шукає сам — її контролер стартує довше за нас

} // namespace tdeckkbd
} // namespace nilka
