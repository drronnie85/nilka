#pragma once
// Вихід звуку для мікшера (audio.cpp): ESP — audio_esp.cpp (I2S), симулятор — sim/sim_audio.cpp (waveOut).
#include <cstddef>
#include <cstdint>

namespace nilka {
namespace audio {
namespace backend {
bool present(); // кодек озвався (полегшена: вихід відкривається згодом)
bool begin(); // audio::RATE, стерео, 16 біт
void end(); // звільнити все (полегшена)
void write(const int16_t* lr, size_t frames); // блокує, доки не прийме
void pause(bool on); // тиша довго — вимкнути вихід
void route(bool level); // перемикач джерела (якщо є на платі)
} // namespace backend
} // namespace audio
} // namespace nilka
