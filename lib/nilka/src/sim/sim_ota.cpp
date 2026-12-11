#ifdef NILKA_SIM
#include <stdio.h>

#include "../os.h"
#include "../ota.h"

namespace nilka {
namespace ota {

namespace {
FILE* f = nullptr;
size_t written = 0;
std::string err;
} // namespace

bool begin(size_t size) {
    f = fopen("nilka_ota.bin", "wb");
    written = 0;
    err = f ? "" : "can't open nilka_ota.bin";
    os::log("[ota] begin %u\n", unsigned(size));
    return f != nullptr;
}

bool write(const void* data, size_t n) {
    if (!f)
        return false;
    written += n;
    return fwrite(data, 1, n, f) == n;
}

bool end() {
    if (!f)
        return false;
    fclose(f);
    f = nullptr;
    // Як справжній образ ESP: перший байт 0xE9
    FILE* r = fopen("nilka_ota.bin", "rb");
    const int c = r ? fgetc(r) : -1;
    if (r)
        fclose(r);
    if (c != 0xE9) {
        err = "not an ESP image";
        return false;
    }
    os::log("[ota] ok, %u bytes (sim — не прошивається)\n", unsigned(written));
    return true;
}

void abort() {
    if (f)
        fclose(f);
    f = nullptr;
    err = "aborted";
}

std::string error() {
    return err;
}

std::string runningPartition() {
    return "sim";
}

} // namespace ota
} // namespace nilka
#endif
