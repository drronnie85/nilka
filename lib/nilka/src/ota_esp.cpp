#ifndef NILKA_SIM
#include <Update.h>
#include <esp_ota_ops.h>

#include "ota.h"

namespace nilka {
namespace ota {

bool begin(size_t size) {
    return Update.begin(size ? size : UPDATE_SIZE_UNKNOWN, U_FLASH);
}

bool write(const void* data, size_t n) {
    return Update.write(static_cast<uint8_t*>(const_cast<void*>(data)), n) == n;
}

bool end() {
    return Update.end(true);
}

void abort() {
    Update.abort();
}

std::string error() {
    return Update.errorString();
}

std::string runningPartition() {
    const esp_partition_t* p = esp_ota_get_running_partition();
    return p ? p->label : "";
}

} // namespace ota
} // namespace nilka
#endif
