#ifndef NILKA_SIM
#include <Arduino.h>
#include <esp_mac.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <esp_memory_utils.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <string.h>

#include "os.h"

#include "config.h"
#include "sysinfo.h"

namespace nilka {
namespace sys {

uint32_t totalHeap() {
    return heap_caps_get_total_size(MALLOC_CAP_INTERNAL);
}

uint32_t totalPsram() {
    return heap_caps_get_total_size(MALLOC_CAP_SPIRAM);
}

uint32_t freePsram() {
    return heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
}

uint32_t freeHeap() {
    return heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
}

namespace {
Heap heapOf(uint32_t caps) {
    return {uint32_t(heap_caps_get_total_size(caps)), uint32_t(heap_caps_get_free_size(caps)),
            uint32_t(heap_caps_get_minimum_free_size(caps)), uint32_t(heap_caps_get_largest_free_block(caps))};
}

// Розміри стеків системних тасків (створені не через os::startTask) — з sdkconfig
uint32_t systemStack(const char* n) {
    static const struct {
        const char* name;
        uint32_t size;
    } known[] = {
        {"IDLE0", CONFIG_FREERTOS_IDLE_TASK_STACKSIZE},
        {"IDLE1", CONFIG_FREERTOS_IDLE_TASK_STACKSIZE},
        {"esp_timer", NILKA_LITE ? 3584 : CONFIG_ESP_TIMER_TASK_STACK_SIZE}, // __wrap_xTaskCreatePinnedToCore
        {"ipc0", CONFIG_ESP_IPC_TASK_STACK_SIZE},
        {"ipc1", CONFIG_ESP_IPC_TASK_STACK_SIZE},
        {"sys_evt", CONFIG_ESP_SYSTEM_EVENT_TASK_STACK_SIZE},
        {"tiT", CONFIG_LWIP_TCPIP_TASK_STACK_SIZE},
        {"tcpip", CONFIG_LWIP_TCPIP_TASK_STACK_SIZE}, // так зветься в Arduino-ядрі
        {"Tmr Svc", CONFIG_FREERTOS_TIMER_TASK_STACK_DEPTH},
#ifdef CONFIG_ESP_WIFI_TASK_STACK_SIZE
        {"wifi", CONFIG_ESP_WIFI_TASK_STACK_SIZE},
#endif
#ifdef CONFIG_ARDUINO_EVENT_TASK_STACK_SIZE
        {"arduino_events", CONFIG_ARDUINO_EVENT_TASK_STACK_SIZE},
#endif
    };
    for (const auto& k : known)
        if (!strcmp(k.name, n))
            return k.size;
    return 0;
}
} // namespace

Heap heapInternal() {
    return heapOf(MALLOC_CAP_INTERNAL);
}

Heap heapPsram() {
    return heapOf(MALLOC_CAP_SPIRAM);
}

std::vector<Task> tasks(uint32_t* totalRunTime) {
    std::vector<Task> out;
    UBaseType_t n = uxTaskGetNumberOfTasks() + 4;
    auto* st = static_cast<TaskStatus_t*>(malloc(sizeof(TaskStatus_t) * n));
    if (!st)
        return out;
    uint32_t total = 0;
    n = uxTaskGetSystemState(st, n, &total);
    if (totalRunTime)
        *totalRunTime = total; // час від старту (одного ядра): таск на одному ядрі — до 100%
    out.reserve(n);
    for (UBaseType_t i = 0; i < n; i++) {
        Task t;
        t.id = uint32_t(st[i].xTaskNumber);
        t.name = st[i].pcTaskName;
        const BaseType_t c = xTaskGetCoreID(st[i].xHandle);
        t.core = c == tskNO_AFFINITY ? -1 : int(c);
        t.priority = int(st[i].uxCurrentPriority);
        t.stack = os::taskStackSize(st[i].pcTaskName);
        if (!t.stack)
            t.stack = systemStack(st[i].pcTaskName);
        t.stackFree = uint32_t(st[i].usStackHighWaterMark); // у ESP-IDF — у байтах
        if (t.stack && t.stackFree > t.stack)
            t.stack = 0; // таблиця не про цей таск (sys_evt Arduino створює сам, іншого розміру) — невідомо
        t.psramStack = esp_ptr_external_ram(st[i].pxStackBase);
        t.runTime = uint32_t(st[i].ulRunTimeCounter);
        out.push_back(std::move(t));
    }
    free(st);
    return out;
}

Info info() {
    Info i;
    i.board = NILKA_BOARD_TITLE;
    const uint16_t rev = ESP.getChipRevision(); // 0.2 -> 2, 1.0 -> 100
    char buf[48];
    snprintf(buf, sizeof(buf), "%s rev %u.%u", ESP.getChipModel(), rev / 100, rev % 100);
    i.chip = buf;
    i.cores = ESP.getChipCores();
    i.cpuMhz = ESP.getCpuFreqMHz();
    os::runInternal([&] { i.flash = ESP.getFlashChipSize(); }); // читає flash
    i.psram = ESP.getPsramSize();
    i.freeHeap = freeHeap();
    i.freePsram = ESP.getFreePsram();
    uint8_t m[6];
    if (esp_read_mac(m, ESP_MAC_WIFI_STA) == ESP_OK) {
        snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
        i.mac = buf;
    }
    i.resetReason = resetReason();
    return i;
}

const char* resetReason() {
    switch (esp_reset_reason()) {
        case ESP_RST_POWERON:
            return "power on";
        case ESP_RST_EXT:
            return "external pin";
        case ESP_RST_SW:
            return "software";
        case ESP_RST_PANIC:
            return "panic (crash)";
        case ESP_RST_INT_WDT:
            return "interrupt watchdog";
        case ESP_RST_TASK_WDT:
            return "task watchdog";
        case ESP_RST_WDT:
            return "watchdog";
        case ESP_RST_DEEPSLEEP:
            return "deep sleep";
        case ESP_RST_BROWNOUT:
            return "brownout";
        case ESP_RST_SDIO:
            return "SDIO";
        case ESP_RST_USB:
            return "USB";
        case ESP_RST_JTAG:
            return "JTAG";
        default:
            return "unknown";
    }
}

void reboot() {
    if (!os::requireRoot("reboot"))
        return;
    esp_restart();
}

} // namespace sys
} // namespace nilka

#endif // NILKA_SIM
