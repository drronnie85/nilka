#include "romfs.h"

#include <nilka.h>

#ifndef NILKA_SIM
namespace {
using nilka::fs::RomFile;
#include "system/romfs_data.h"
} // namespace
#endif

namespace sys {

void mountRom() {
#ifndef NILKA_SIM
    // Окремого VFS немає (у ядрі 8 слотів, дев'ятий ламав сокети lwip): /rom обслуговує проксі /flash
    const size_t n = sizeof(ROM_FILES) / sizeof(ROM_FILES[0]);
    nilka::fs::setRom(ROM_FILES, n);
    size_t bytes = 0;
    for (size_t i = 0; i < n; i++)
        bytes += ROM_FILES[i].size;
    nilka::os::log("[rom] %u files, %u bytes\n", unsigned(n), unsigned(bytes));
#endif
}

} // namespace sys
