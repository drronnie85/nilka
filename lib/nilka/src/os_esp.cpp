#ifndef NILKA_SIM
#include "os.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <stdarg.h>

namespace nilka {
namespace os {

uint32_t millis() {
    return ::millis();
}

void sleepMs(uint32_t ms) {
    vTaskDelay(pdMS_TO_TICKS(ms));
}

void log(const char* fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    Serial.print(buf);
}

void* allocDma(size_t bytes) {
    return heap_caps_malloc(bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
}

void startTask(const char* name, TaskFn fn, void* arg, uint32_t stackBytes, int priority, int core) {
    xTaskCreatePinnedToCore(fn, name, stackBytes, arg, priority, nullptr, core < 0 ? tskNO_AFFINITY : core);
}

RecursiveMutex::RecursiveMutex() : h(xSemaphoreCreateRecursiveMutex()) {
}
RecursiveMutex::~RecursiveMutex() {
    vSemaphoreDelete(static_cast<SemaphoreHandle_t>(h));
}

bool RecursiveMutex::lock(uint32_t timeoutMs) {
    const TickType_t t = timeoutMs == UINT32_MAX ? portMAX_DELAY : pdMS_TO_TICKS(timeoutMs);
    return xSemaphoreTakeRecursive(static_cast<SemaphoreHandle_t>(h), t) == pdTRUE;
}

void RecursiveMutex::unlock() {
    xSemaphoreGiveRecursive(static_cast<SemaphoreHandle_t>(h));
}

Queue::Queue(size_t itemSize, int length) : h(xQueueCreate(length, itemSize)) {
}
Queue::~Queue() {
    vQueueDelete(static_cast<QueueHandle_t>(h));
}
bool Queue::send(const void* item) {
    return xQueueSend(static_cast<QueueHandle_t>(h), item, 0) == pdTRUE;
}
bool Queue::receive(void* item) {
    return xQueueReceive(static_cast<QueueHandle_t>(h), item, 0) == pdTRUE;
}

} // namespace os
} // namespace nilka

#endif // NILKA_SIM
