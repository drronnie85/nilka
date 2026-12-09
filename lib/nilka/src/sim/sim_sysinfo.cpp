#ifdef NILKA_SIM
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

} // namespace sys
} // namespace nilka

#endif // NILKA_SIM
