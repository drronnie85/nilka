#pragma once
// Байтовий канал до мосту: ESP — UART (btaudio_esp.cpp), симулятор — вигаданий міст (sim/sim_btaudio.cpp).
#include <cstddef>
#include <cstdint>

namespace nilka {
namespace btaudio {
namespace link {
bool begin();
void end(); // звільнити порт і буфери
void write(const uint8_t* data, size_t n);
size_t read(uint8_t* data, size_t max); // неблокуюче
} // namespace link
} // namespace btaudio
} // namespace nilka
