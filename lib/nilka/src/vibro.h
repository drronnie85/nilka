#pragma once
// Вібромотор (Knob: драйвер DRV2605 + LRA на I2C-шині тачу). Плата вмикає NILKA_HAS_VIBRO;
// чи чип справді озвався — available() (перевіряється в begin()).
#include <cstdint>

namespace nilka {
namespace vibro {

// Готові ефекти з бібліотеки DRV2605 (номери 1..123 — див. даташит, табл. 11.2)
enum Effect : int {
    StrongClick = 1,
    SharpClick = 4,
    SoftBump = 7,
    DoubleClick = 10,
    TripleClick = 12,
    Buzz = 47,
    Tick = 24, // «sharp tick» — для клаців енкодера
    Alert = 16, // 1000 мс
};

bool available();
void begin();
void play(int effect); // асинхронно
void pulse(uint32_t ms, int strength = 100); // гудіння заданої сили 0..100
void stop();
// Налагодження: записати регістр драйвера (value >= 0) і прочитати його; -1 — немає / помилка
int reg(uint8_t r, int value = -1);

} // namespace vibro
} // namespace nilka
