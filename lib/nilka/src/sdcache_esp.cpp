#ifndef NILKA_SIM
// Диск FAT для SD-картки зі збиранням дрібних записів (fs::WriteBatch).
// FAT на кожне закриття файлу пише по сектору в різні місця: дані, дві копії FAT, запис теки. Стара картка на такий стрибок
// витрачає ~40 мс, тож файл на 700 байтів коштував 230 мс. Доки живе WriteBatch, дрібні записи лягають у PSRAM, а на картку
// йдуть пачкою: за зростанням сектора, сусідні — однією командою. Читання по сектору (FAT, теки) — теж із цієї пам'яті.
#include "config.h"

#if NILKA_SD_MMC || NILKA_SD_SPI
#include <string.h>

#include <algorithm>

#include <diskio_impl.h>
#include <diskio_sdmmc.h>
#include <sdmmc_cmd.h>

#include "filesystem.h"
#include "os.h"
#include "sdcache.h"

namespace nilka {
namespace fs {

namespace {

constexpr size_t SECTOR = 512;
constexpr size_t SLOTS = 512; // 256 КБ
constexpr size_t HASH = SLOTS * 2;
constexpr size_t SMALL = 16; // більші записи — одразу на картку
constexpr size_t RUN = 64; // секторів в одній команді
constexpr uint32_t MAX_AGE = 2000; // мс: довше дані в пам'яті не тримати (живлення може зникнути)
constexpr uint16_t NONE = 0xFFFF;

struct Cache {
    uint32_t sector[SLOTS];
    bool dirty[SLOTS];
    uint16_t hash[HASH]; // сектор -> комірка, лінійні проби
    uint16_t order[SLOTS];
    uint8_t data[SLOTS][SECTOR];
    uint8_t run[RUN][SECTOR];
};

sdmmc_card_t* disk = nullptr;
Cache* cache = nullptr; // лише поки є WriteBatch
size_t used = 0;
size_t dirtyCount = 0;
uint32_t dirtySince = 0;
int batches = 0;
bool failed = false;

os::RecursiveMutex& mtx() {
    static os::RecursiveMutex m;
    return m;
}

struct Guard {
    Guard() {
        mtx().lock();
    }
    ~Guard() {
        mtx().unlock();
    }
};

void clear() {
    used = dirtyCount = 0;
    memset(cache->hash, 0xFF, sizeof(cache->hash));
}

size_t probe(uint32_t s) { // місце в hash: з цим сектором або вільне
    size_t h = (s * 2654435761u) % HASH;
    while (cache->hash[h] != NONE && cache->sector[cache->hash[h]] != s)
        h = (h + 1) % HASH;
    return h;
}

bool flush() {
    if (!cache || !dirtyCount)
        return true;
    size_t n = 0;
    for (size_t i = 0; i < used; i++)
        if (cache->dirty[i])
            cache->order[n++] = uint16_t(i);
    std::sort(cache->order, cache->order + n, [](uint16_t a, uint16_t b) { return cache->sector[a] < cache->sector[b]; });
    bool ok = true;
    for (size_t i = 0; i < n;) {
        const uint32_t first = cache->sector[cache->order[i]];
        size_t k = 0;
        while (i + k < n && k < RUN && cache->sector[cache->order[i + k]] == first + k) {
            memcpy(cache->run[k], cache->data[cache->order[i + k]], SECTOR);
            k++;
        }
        if (sdmmc_write_sectors(disk, cache->run, first, k) == ESP_OK) {
            for (size_t j = 0; j < k; j++)
                cache->dirty[cache->order[i + j]] = false;
            dirtyCount -= k;
        } else {
            ok = false;
        }
        i += k;
    }
    if (!ok) {
        failed = true;
        dirtySince = os::millis(); // не пробувати знову на кожен запис
        os::log("[fs] sd: write error\n");
    }
    return ok;
}

// Комірка для сектора (нова — вміст не заповнено); nullptr — місця немає й картка не пише
uint8_t* slot(uint32_t s, bool dirty) {
    size_t h = probe(s);
    if (cache->hash[h] == NONE) {
        if (used == SLOTS) {
            if (!flush())
                return nullptr;
            clear();
            h = probe(s);
        }
        cache->sector[used] = s;
        cache->dirty[used] = false;
        cache->hash[h] = uint16_t(used++);
    }
    const uint16_t i = cache->hash[h];
    if (dirty && !cache->dirty[i]) {
        cache->dirty[i] = true;
        if (dirtyCount++ == 0)
            dirtySince = os::millis();
    }
    return cache->data[i];
}

DSTATUS dInit(unsigned char) {
    return 0;
}

DRESULT dRead(unsigned char, unsigned char* buf, uint32_t s, UINT n) {
    Guard g;
    if (!disk)
        return RES_NOTRDY;
    if (cache && n == 1) {
        const uint16_t i = cache->hash[probe(s)];
        if (i != NONE) {
            memcpy(buf, cache->data[i], SECTOR);
            return RES_OK;
        }
    }
    if (sdmmc_read_sectors(disk, buf, s, n) != ESP_OK)
        return RES_ERROR;
    if (!cache)
        return RES_OK;
    if (n == 1) {
        if (uint8_t* d = slot(s, false))
            memcpy(d, buf, SECTOR);
        return RES_OK;
    }
    for (UINT k = 0; k < n; k++) { // новіше, ніж на картці
        const uint16_t i = cache->hash[probe(s + k)];
        if (i != NONE)
            memcpy(buf + k * SECTOR, cache->data[i], SECTOR);
    }
    return RES_OK;
}

DRESULT dWrite(unsigned char, const unsigned char* buf, uint32_t s, UINT n) {
    Guard g;
    if (!disk)
        return RES_NOTRDY;
    if (!cache)
        return sdmmc_write_sectors(disk, buf, s, n) == ESP_OK ? RES_OK : RES_ERROR;
    if (n <= SMALL) {
        for (UINT k = 0; k < n; k++) {
            uint8_t* d = slot(s + k, true);
            if (!d)
                return RES_ERROR;
            memcpy(d, buf + k * SECTOR, SECTOR);
        }
        return os::millis() - dirtySince < MAX_AGE || flush() ? RES_OK : RES_ERROR;
    }
    if (sdmmc_write_sectors(disk, buf, s, n) != ESP_OK)
        return RES_ERROR;
    for (UINT k = 0; k < n; k++) {
        const uint16_t i = cache->hash[probe(s + k)];
        if (i == NONE)
            continue;
        memcpy(cache->data[i], buf + k * SECTOR, SECTOR);
        if (cache->dirty[i]) {
            cache->dirty[i] = false;
            dirtyCount--;
        }
    }
    return RES_OK;
}

DRESULT dIoctl(unsigned char, unsigned char cmd, void* out) {
    Guard g;
    if (!disk)
        return RES_NOTRDY;
    switch (cmd) {
    case CTRL_SYNC: // sdmmc_write_sectors повертається, коли картка дописала; під час WriteBatch — відкладено
        return RES_OK;
    case GET_SECTOR_COUNT:
        *static_cast<LBA_t*>(out) = disk->csd.capacity;
        return RES_OK;
    case GET_SECTOR_SIZE:
        *static_cast<WORD*>(out) = WORD(disk->csd.sector_size);
        return RES_OK;
    }
    return RES_ERROR;
}

} // namespace

void sdCacheAttach(sdmmc_card_t* card) {
    const BYTE drive = ff_diskio_get_pdrv_card(card);
    if (drive == 0xFF || card->csd.sector_size != int(SECTOR))
        return; // лишається драйвер IDF
    Guard g;
    disk = card;
    static const ff_diskio_impl_t impl = {dInit, dInit, dRead, dWrite, dIoctl};
    ff_diskio_register(drive, &impl);
}

void sdCacheDrop(bool detach) {
    Guard g;
    if (cache) {
        flush();
        clear();
    }
    if (detach)
        disk = nullptr;
}

WriteBatch::WriteBatch() {
    Guard g;
    if (batches++)
        return;
    failed = false;
    if (!disk)
        return;
    cache = static_cast<Cache*>(os::reallocLarge(nullptr, sizeof(Cache))); // немає пам'яті — просто повільніше
    if (cache)
        clear();
}

bool WriteBatch::finish() {
    Guard g;
    if (done)
        return ok;
    done = true;
    flush();
    ok = !failed;
    if (--batches == 0 && cache) {
        os::reallocLarge(cache, 0);
        cache = nullptr;
        used = dirtyCount = 0;
    }
    return ok;
}

} // namespace fs
} // namespace nilka

#else // без картки
#include "filesystem.h"
namespace nilka {
namespace fs {
WriteBatch::WriteBatch() {}
bool WriteBatch::finish() {
    return true;
}
} // namespace fs
} // namespace nilka
#endif
#endif // NILKA_SIM
