#ifdef NILKA_SIM
#include <stdlib.h>

#include <thread>

#include "../config.h"
#include "../sysinfo.h"

namespace nilka {
namespace sys {

Info info() {
    Info i{};
    i.board = NILKA_BOARD_TITLE;
    i.chip = "Simulator (Win32)";
    i.cores = int(std::thread::hardware_concurrency());
    return i;
}

const char* resetReason() {
    return "power on";
}

void reboot() {
    _Exit(0);
}

} // namespace sys
} // namespace nilka

#endif // NILKA_SIM
