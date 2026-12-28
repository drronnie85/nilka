#pragma once
// Датчик руху: прискорення (g), обертання (градуси за секунду), кроки. Плата вмикає його NILKA_HAS_IMU; без нього available() == false.
// Працює, поки він комусь потрібен (acquire / watch); решту часу спить. Будь-який таск.
#include <cstdint>

namespace nilka {
namespace imu {

struct Sample {
    float ax = 0, ay = 0, az = 0; // g; екраном догори нерухомо — 0, 0, 1. Осі екрана: x — праворуч, y — вгору, z — до людини
    float gx = 0, gy = 0, gz = 0; // градуси за секунду довкола тих самих осей
};

bool available();
bool acquire(); // false — датчика немає або не відповідає. Кожному acquire — свій release
void release();
bool read(Sample& s);
uint32_t steps(); // від увімкнення пристрою; рахує сам датчик, лише поки працює

void watch(bool on); // стежити, чи пристрій зрушили (для moved)
bool moved(); // зрушили від попереднього виклику

} // namespace imu
} // namespace nilka
