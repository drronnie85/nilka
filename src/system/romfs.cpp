#include "romfs.h"

#include <nilka.h>

#ifndef NILKA_SIM
#include <algorithm>
#include <cstring>
#include <string>

#include "system/shell/gzstream.h"

namespace {
using nilka::fs::RomFile;
#if NILKA_LITE
#include "system/romfs_data_lite.h"
#else
#include "system/romfs_data.h"
#endif

// Файли, яким стиснення допомагає, romfs.py пише як gzip (packed > 0): розпакувати все після head
bool unpack(const RomFile& f, uint8_t* out) {
    size_t inPos = 0, outPos = 0;
    const size_t size = f.size - f.head;
    std::string err;
    const bool ok = gz::decompress(
        [&](uint8_t* b, size_t n) {
            n = std::min(n, f.packed - inPos);
            memcpy(b, f.data + f.head + inPos, n);
            inPos += n;
            return n;
        },
        [&](const uint8_t* d, size_t n) {
            if (n > size - outPos)
                return false;
            memcpy(out + outPos, d, n);
            outPos += n;
            return true;
        },
        err, size);
    if (!ok)
        nilka::os::log("[rom] %s: %s\n", f.path, err.c_str());
    return ok && outPos == size;
}
} // namespace
#endif

namespace sys {

void mountRom() {
#ifndef NILKA_SIM
    // Окремого VFS немає (у ядрі 8 слотів, дев'ятий ламав сокети lwip): /rom обслуговує проксі /flash
    const size_t n = ROM_COUNT; // 0 — збірка NILKA_NO_ROM: /rom читається з /flash/.rom
    nilka::fs::setRom(ROM_FILES, n, unpack);
    size_t bytes = 0, stored = 0;
    for (size_t i = 0; i < n; i++) {
        bytes += ROM_FILES[i].size;
        stored += ROM_FILES[i].packed ? ROM_FILES[i].head + ROM_FILES[i].packed : ROM_FILES[i].size;
    }
    nilka::os::log("[rom] %u files, %u bytes (%u in firmware)\n", unsigned(n), unsigned(bytes), unsigned(stored));
#endif
}

} // namespace sys
