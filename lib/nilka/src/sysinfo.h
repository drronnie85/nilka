#pragma once
// Відомості про залізо: чип, пам'ять, MAC. ESP — sysinfo_esp.cpp, симулятор — sim/sim_sysinfo.cpp.
#include <stdint.h>

#include <string>
#include <vector>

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

// Діагностика пам'яті (shell: ps, free)
struct Heap {
    uint32_t total, free, minFree, largest; // minFree — найменше вільне з моменту старту; largest — найбільший блок
};
Heap heapInternal();
Heap heapPsram(); // нулі — немає PSRAM

struct Task {
    uint32_t id = 0; // номер таска (імена повторюються)
    std::string name;
    int core; // -1 — будь-яке
    int priority;
    uint32_t stack; // розмір стеку, байти (0 — невідомо)
    uint32_t stackFree; // найменший запас стеку за весь час, байти
    bool psramStack;
    uint32_t runTime = 0; // лічильник часу виконання (одиниці — як totalRunTime), 0 — невідомо
};
// totalRunTime — час від старту в тих самих одиницях (CPU% у top, як у Linux: ядро = 100%). Симулятор — порожньо
std::vector<Task> tasks(uint32_t* totalRunTime = nullptr);
void reboot(); // ESP — esp_restart(), симулятор — вихід

} // namespace sys
} // namespace nilka
