#pragma once
// Оновлення прошивки «по повітрю»: образ пишеться в інший слот app (OTA), після end() — перезапуск у нього.
// ESP — Arduino Update; симулятор — файл nilka_ota.bin.
#include <stddef.h>
#include <stdint.h>

#include <string>

namespace nilka {
namespace ota {

bool begin(size_t size); // size 0 — невідомо (до кінця слота)
bool write(const void* data, size_t n);
bool end(); // перевірка й перемикання слота; true — можна перезапускати
void abort();
std::string error(); // остання помилка
std::string runningPartition(); // "app0"

} // namespace ota
} // namespace nilka
