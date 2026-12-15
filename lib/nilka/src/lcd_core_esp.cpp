#ifndef NILKA_SIM
#include "lcd_core.h"
#include "os.h"

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

namespace nilka {
namespace lcdcore {

namespace {
struct Req {
    void (*fn)(void*);
    void* arg;
};
int core = -1;
QueueHandle_t queue = nullptr;
SemaphoreHandle_t done = nullptr; // помічник виконав запит
SemaphoreHandle_t callers = nullptr; // по одному запиту за раз (done — один на всіх)

void helper(void*) {
    Req r;
    for (;;) {
        if (xQueueReceive(queue, &r, portMAX_DELAY) == pdTRUE) {
            r.fn(r.arg);
            xSemaphoreGive(done);
        }
    }
}
} // namespace

void begin() {
    if (queue)
        return;
    core = xPortGetCoreID();
    queue = xQueueCreate(1, sizeof(Req));
    done = xSemaphoreCreateBinary();
    callers = xSemaphoreCreateMutex();
    // Пріоритет вище за всіх, хто малює (LVGL, "lua push", шпалери): запит виконується одразу. Стек — внутрішня RAM
    // (передача SPI); сам запит — лише постановка в чергу esp_lcd (і очікування місця в ній)
    xTaskCreatePinnedToCore(helper, "lcd", 3072, nullptr, 10, nullptr, core); // наші таски — до 5
}

void run(void (*fn)(void*), void* arg) {
    if (!queue || xPortGetCoreID() == core) {
        fn(arg);
        return;
    }
    xSemaphoreTake(callers, portMAX_DELAY);
    const Req r{fn, arg};
    xQueueSend(queue, &r, portMAX_DELAY);
    xSemaphoreTake(done, portMAX_DELAY);
    xSemaphoreGive(callers);
}

} // namespace lcdcore
} // namespace nilka
#endif
