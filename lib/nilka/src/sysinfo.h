#pragma once
// Відомості про залізо: чип, пам'ять, MAC. ESP — sysinfo_esp.cpp, симулятор — sim/sim_sysinfo.cpp.
#include <stdint.h>

#include <string>

namespace nilka {
namespace sys {

struct Info {
    const char* board; // NILKA_BOARD_TITLE
    std::string chip; // "ESP32-S3 rev 0.2"
    int cores;
    int cpuMhz; // 0 — невідомо
    uint32_t flash; // байти, 0 — невідомо
    uint32_t psram;
    uint32_t freeHeap;
    uint32_t freePsram;
    std::string mac; // "" — немає
    const char* resetReason = ""; // чому стартували востаннє (panic, watchdog, ...)
};

Info info();
uint32_t freeHeap(); // вільна внутрішня RAM (швидко — для статусбару)
uint32_t totalHeap(); // уся внутрішня RAM купи
uint32_t freePsram(); // вільна PSRAM (0 — немає)
uint32_t totalPsram();
const char* resetReason();
void reboot(); // ESP — esp_restart(), симулятор — вихід

} // namespace sys
} // namespace nilka
