#pragma once
// Баззер (Лілка: п'єзо на LEDC). Якщо його немає, але є звук (audio) — баззер емулюється квадратною хвилею
// через мікшер, тож available() true. Мелодії — як у Keira: {частота, розмір ноти}, тривалість =
// (60000 / tempo) / |розмір|, від'ємний розмір — з крапкою (x1.5), частота 0 — пауза.
#include <cstdint>
#include <vector>

namespace nilka {
namespace buzzer {

struct Note {
    uint16_t freq;
    int16_t size;
};

bool available();
bool hardware(); // справжній баззер, а не емуляція
void begin();
void play(uint32_t freq, uint32_t ms = 0); // 0 — доки не зупинять
void playMelody(const std::vector<Note>& melody, uint32_t tempo); // tempo 0 — size у мілісекундах
void stop();
bool playing();

} // namespace buzzer
} // namespace nilka
