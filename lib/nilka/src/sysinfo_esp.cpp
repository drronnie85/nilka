#ifndef NILKA_SIM
#include <Arduino.h>
#include <esp_mac.h>

#include "config.h"
#include "sysinfo.h"

namespace nilka {
namespace sys {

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
    i.freeHeap = ESP.getFreeHeap();
    i.freePsram = ESP.getFreePsram();
    uint8_t m[6];
    if (esp_read_mac(m, ESP_MAC_WIFI_STA) == ESP_OK) {
        snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]);
        i.mac = buf;
    }
    return i;
}

void reboot() {
    esp_restart();
}

} // namespace sys
} // namespace nilka

#endif // NILKA_SIM
