#pragma once
#include <driver/sdmmc_types.h>

namespace nilka {
namespace fs {

// Свій драйвер диска FAT для змонтованої картки (sdcache_esp.cpp)
void sdCacheAttach(sdmmc_card_t* card);
// Дописати зібране; detach — картку відмонтовують
void sdCacheDrop(bool detach);

} // namespace fs
} // namespace nilka
