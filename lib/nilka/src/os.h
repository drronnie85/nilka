#pragma once
// Мінімальний шар ОС, щоб спільний код (input, ui, застосунки) не залежав від Arduino/FreeRTOS.
// Реалізації: os_esp.cpp (ESP32: Arduino + FreeRTOS) і sim/sim_win32.cpp (ПК-симулятор: std::thread).
#include <stddef.h>
#include <stdint.h>

namespace nilka {
namespace os {

uint32_t millis();
void sleepMs(uint32_t ms);
void log(const char* fmt, ...);

// Консоль (ESP — Serial, USB COM-порт; sim — нічого не читає, пише в stdout): для shell через COM-порт
bool consoleAvailable(); // є непрочитане введення (не забирає його)
size_t consoleRead(uint8_t* buf, size_t n); // неблокуюче; 0 — нічого немає
void consoleWrite(const char* s, size_t n);

// Буфер для DMA-передачі на дисплей (на ESP — внутрішня DMA-пам'ять)
void* allocDma(size_t bytes);

// Велика пам'ять (ESP — PSRAM, якщо є; інакше звичайна). n == 0 — звільнити, повертає nullptr.
void* reallocLarge(void* p, size_t n);
// Буфер кадру для DMA прямо з PSRAM: вирівняний на 64 байти (рядок кешу). Звільняти freeFrame.
void* allocFrame(size_t n);
void freeFrame(void* p);

using TaskFn = void (*)(void*);
// core: -1 — будь-яке ядро. fn може повернутись — таск завершиться сам.
// psramStack — стек у PSRAM (береже внутрішню RAM); НЕ для тасків, що пишуть у flash (LittleFS, NVS):
// з вимкненим кешем flash стек у PSRAM недоступний.
void startTask(const char* name, TaskFn fn, void* arg, uint32_t stackBytes, int priority, int core, bool psramStack = false);
// Мінімальний запас стеку поточного таску за весь час (байти); 0 — невідомо (sim)
uint32_t stackFree();
uint32_t taskStackSize(const char* name); // розмір стеку таску, запущеного startTask (0 — невідомо)

class RecursiveMutex {
public:
    RecursiveMutex();
    ~RecursiveMutex();
    bool lock(uint32_t timeoutMs = UINT32_MAX);
    void unlock();
    RecursiveMutex(const RecursiveMutex&) = delete;
    RecursiveMutex& operator=(const RecursiveMutex&) = delete;

private:
    void* h;
};

// Черга елементів фіксованого розміру, неблокуюча (send з таску, receive з іншого)
class Queue {
public:
    Queue(size_t itemSize, int length);
    ~Queue();
    bool send(const void* item); // false, якщо повна
    bool receive(void* item); // false, якщо порожня
    Queue(const Queue&) = delete;
    Queue& operator=(const Queue&) = delete;

private:
    void* h;
};

} // namespace os
} // namespace nilka
