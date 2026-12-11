#ifndef NILKA_SIM
#include "os.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <stdarg.h>
#include <string.h>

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

bool consoleAvailable() {
    return Serial.available() > 0;
}

size_t consoleRead(uint8_t* buf, size_t n) {
    const int a = Serial.available();
    if (a <= 0)
        return 0;
    return Serial.read(buf, n < size_t(a) ? n : size_t(a));
}

void consoleWrite(const char* s, size_t n) {
    Serial.write(reinterpret_cast<const uint8_t*>(s), n);
}

void* allocDma(size_t bytes) {
    return heap_caps_malloc(bytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
}

void* reallocLarge(void* p, size_t n) {
    if (n == 0) {
        heap_caps_free(p);
        return nullptr;
    }
    void* r = heap_caps_realloc(p, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return r ? r : heap_caps_realloc(p, n, MALLOC_CAP_8BIT);
}

void* allocFrame(size_t n) {
    void* p = heap_caps_aligned_alloc(64, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : heap_caps_aligned_alloc(64, n, MALLOC_CAP_8BIT);
}

void freeFrame(void* p) {
    heap_caps_free(p);
}

namespace {
struct TaskStart {
    TaskFn fn;
    void* arg;
    bool caps; // створено з ...WithCaps — видаляти відповідно
};

// Задача FreeRTOS не може просто повернутись — видаляємо себе
void taskTrampoline(void* p) {
    TaskStart s = *static_cast<TaskStart*>(p);
    delete static_cast<TaskStart*>(p);
    s.fn(s.arg);
    if (s.caps)
        vTaskDeleteWithCaps(nullptr);
    else
        vTaskDelete(nullptr);
}
} // namespace

// Розміри стеків для shell "ps" (FreeRTOS їх не зберігає)
struct StackRec {
    char name[configMAX_TASK_NAME_LEN];
    uint32_t size;
};
StackRec stackRecs[32];
portMUX_TYPE stackRecsMux = portMUX_INITIALIZER_UNLOCKED;

void rememberStack(const char* name, uint32_t size) {
    portENTER_CRITICAL(&stackRecsMux);
    StackRec* freeRec = nullptr;
    for (StackRec& r : stackRecs) {
        if (!strncmp(r.name, name, sizeof(r.name))) {
            r.size = size;
            portEXIT_CRITICAL(&stackRecsMux);
            return;
        }
        if (!r.name[0] && !freeRec)
            freeRec = &r;
    }
    if (freeRec) {
        strncpy(freeRec->name, name, sizeof(freeRec->name) - 1);
        freeRec->size = size;
    }
    portEXIT_CRITICAL(&stackRecsMux);
}

uint32_t taskStackSize(const char* name) {
    uint32_t size = 0;
    portENTER_CRITICAL(&stackRecsMux);
    for (const StackRec& r : stackRecs)
        if (r.name[0] && !strncmp(r.name, name, sizeof(r.name)))
            size = r.size;
    portEXIT_CRITICAL(&stackRecsMux);
    return size;
}

void startTask(const char* name, TaskFn fn, void* arg, uint32_t stackBytes, int priority, int core, bool psramStack) {
    rememberStack(name, stackBytes);
    psramStack = psramStack && heap_caps_get_total_size(MALLOC_CAP_SPIRAM) > 0;
    auto* s = new TaskStart{fn, arg, psramStack};
    const BaseType_t c = core < 0 ? tskNO_AFFINITY : core;
    const BaseType_t ok = psramStack
        ? xTaskCreatePinnedToCoreWithCaps(taskTrampoline, name, stackBytes, s, priority, nullptr, c, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
        : xTaskCreatePinnedToCore(taskTrampoline, name, stackBytes, s, priority, nullptr, c);
    if (ok != pdPASS) {
        log("[os] can't start task %s\n", name);
        delete s;
    }
}

uint32_t stackFree() {
    return uint32_t(uxTaskGetStackHighWaterMark(nullptr));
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
