#ifdef NILKA_SIM
#include <stdlib.h>

#include <thread>

#include "sim.h"
#include "../config.h"
#include "../os.h"
#include "../sysinfo.h"

namespace nilka {
namespace sys {

Info info() {
    Info i{};
    i.board = NILKA_BOARD_TITLE;
    i.chip = "Simulator (Win32)";
    i.cores = int(std::thread::hardware_concurrency());
    i.psram = totalPsram();
    return i;
}

uint32_t totalHeap() {
    return 320 * 1024;
}

uint32_t totalPsram() {
    return NILKA_LITE ? 0 : 8 * 1024 * 1024;
}

uint32_t freePsram() {
    if (NILKA_LITE)
        return 0;
    return sim::freePsramKb ? sim::freePsramKb * 1024 : 7 * 1024 * 1024 + 300 * 1024; // вигадане, як і freeHeap
}

uint32_t freeHeap() {
    return sim::freeRamKb ? sim::freeRamKb * 1024 : 190 * 1024; // вигадане — щоб статусбар у симуляторі виглядав як на залізі
}

Heap heapInternal() {
    return {totalHeap(), freeHeap(), freeHeap(), freeHeap()};
}

Heap heapPsram() {
    return {totalPsram(), freePsram(), freePsram(), freePsram()};
}

std::vector<Task> tasks(uint32_t* totalRunTime) {
    if (totalRunTime)
        *totalRunTime = 0;
    return {};
}

const char* resetReason() {
    return "power on";
}

void reboot() {
    if (!nilka::os::requireRoot("reboot"))
        return;
    _Exit(0);
}

} // namespace sys
} // namespace nilka

#endif // NILKA_SIM
