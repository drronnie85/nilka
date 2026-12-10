#ifndef NILKA_SIM
#include <Arduino.h>
#include <esp_mac.h>
#include <esp_heap_caps.h>
#include <esp_system.h>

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

Info info() {
    Info i;
    i.board = NILKA_BOARD_TITLE;
    const uint16_t rev = ESP.getChipRevision(); // 0.2 -> 2, 1.0 -> 100
    char buf[48];
    snprintf(buf, sizeof(buf), "%s rev %u.%u", ESP.getChipModel(), rev / 100, rev % 100);
    i.chip = buf;
    i.cores = ESP.getChipCores();
    i.cpuMhz = ESP.getCpuFreqMHz();
    i.flash = ESP.getFlashChipSize();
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
    esp_restart();
}

} // namespace sys
} // namespace nilka

#endif // NILKA_SIM
