#pragma once
// Вбудована клавіатура Cardputer Adv (контролер матриці TCA8418 на I2C) -> nilka::kbd
namespace nilka {
namespace tcakbd {

void begin();
void poll(); // таск вводу

} // namespace tcakbd
} // namespace nilka
