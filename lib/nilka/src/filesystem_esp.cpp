#ifndef NILKA_SIM
#include "config.h" // NILKA_SD_* — до умовних include нижче

#include <LittleFS.h>
#include <dirent.h>
#include <errno.h>
#include <esp_vfs.h>
#include <esp_vfs_fat.h>
#include <fcntl.h>
#include <utime.h>
#include <sdmmc_cmd.h>
#include <sys/stat.h>
#include <unistd.h>

#if NILKA_SD_MMC
#include <driver/sdmmc_host.h>
#elif NILKA_SD_SPI
#include <driver/sdspi_host.h>
#endif

#include "filesystem.h"
#include "os.h"

namespace nilka {
namespace fs {

void sortEntries(std::vector<Entry>& v);

namespace {

bool flashOk = false;
sdmmc_card_t* card = nullptr;
sdmmc_card_t rawCard; // режим USB-флешки
bool raw = false;

#if NILKA_SD_MMC
sdmmc_host_t sdHost() {
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.max_freq_khz = SDMMC_FREQ_HIGHSPEED;
    return host;
}

sdmmc_slot_config_t sdSlot() {
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 4;
    slot.clk = gpio_num_t(NILKA_SD_CLK);
    slot.cmd = gpio_num_t(NILKA_SD_CMD);
    slot.d0 = gpio_num_t(NILKA_SD_D0);
    slot.d1 = gpio_num_t(NILKA_SD_D1);
    slot.d2 = gpio_num_t(NILKA_SD_D2);
    slot.d3 = gpio_num_t(NILKA_SD_D3);
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
    return slot;
}
#elif NILKA_SD_SPI
// Шину SPI2 вже ініціалізував дисплей — лише додаємо пристрій
sdmmc_host_t sdHost() {
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SPI2_HOST;
    return host;
}

sdspi_device_config_t sdDevice() {
    sdspi_device_config_t dev = SDSPI_DEVICE_CONFIG_DEFAULT();
    dev.host_id = SPI2_HOST;
    dev.gpio_cs = gpio_num_t(NILKA_SDCARD_CS);
    return dev;
}
#endif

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

// ---- /flash: VFS-проксі над LittleFS (змонтованою в LFS) ----
// Таски зі стеком у PSRAM не можуть самі працювати з flash (кеш вимкнено — стек недоступний), тож кожна
// операція йде через os::runInternal: з внутрішнього стеку — напряму, з PSRAM — таском "flashio".
// Так усе stdio над /flash (fopen у shell, Lua io, FTP, LVGL) працює з будь-якого таску.
const char* const LFS = "/lfs";

std::string lfsPath(const char* p) {
    return std::string(LFS) + p;
}

template <class F>
auto viaInternal(F f) -> decltype(f()) {
    decltype(f()) r{};
    int err = 0;
    os::runInternal([&] {
        errno = 0;
        r = f();
        err = errno;
    });
    errno = err;
    return r;
}

struct ProxyDir {
    DIR base; // перше поле: VFS заповнює dd_vfs_idx
    DIR* inner;
    struct dirent ent;
};

ssize_t pxWrite(void*, int fd, const void* d, size_t n) {
    return viaInternal([&] { return ::write(fd, d, n); });
}
ssize_t pxRead(void*, int fd, void* d, size_t n) {
    return viaInternal([&] { return ::read(fd, d, n); });
}
ssize_t pxPread(void*, int fd, void* d, size_t n, off_t off) {
    return viaInternal([&] { return ::pread(fd, d, n, off); });
}
ssize_t pxPwrite(void*, int fd, const void* d, size_t n, off_t off) {
    return viaInternal([&] { return ::pwrite(fd, d, n, off); });
}
off_t pxLseek(void*, int fd, off_t off, int mode) {
    return viaInternal([&] { return ::lseek(fd, off, mode); });
}
int pxOpen(void*, const char* path, int flags, int mode) {
    const std::string p = lfsPath(path);
    return viaInternal([&] { return ::open(p.c_str(), flags, mode); });
}
int pxClose(void*, int fd) {
    return viaInternal([&] { return ::close(fd); });
}
int pxFstat(void*, int fd, struct stat* st) {
    return viaInternal([&] { return ::fstat(fd, st); });
}
int pxFsync(void*, int fd) {
    return viaInternal([&] { return ::fsync(fd); });
}
int pxFtruncate(void*, int fd, off_t len) {
    return viaInternal([&] { return ::ftruncate(fd, len); });
}
int pxFcntl(void*, int fd, int cmd, int arg) {
    return viaInternal([&] { return ::fcntl(fd, cmd, arg); });
}
int pxStat(void*, const char* path, struct stat* st) {
    const std::string p = lfsPath(path);
    return viaInternal([&] { return ::stat(p.c_str(), st); });
}
int pxUnlink(void*, const char* path) {
    const std::string p = lfsPath(path);
    return viaInternal([&] { return ::unlink(p.c_str()); });
}
int pxRename(void*, const char* a, const char* b) {
    const std::string pa = lfsPath(a), pb = lfsPath(b);
    return viaInternal([&] { return ::rename(pa.c_str(), pb.c_str()); });
}
int pxMkdir(void*, const char* path, mode_t mode) {
    const std::string p = lfsPath(path);
    return viaInternal([&] { return ::mkdir(p.c_str(), mode); });
}
int pxRmdir(void*, const char* path) {
    const std::string p = lfsPath(path);
    return viaInternal([&] { return ::rmdir(p.c_str()); });
}
int pxAccess(void*, const char* path, int amode) {
    const std::string p = lfsPath(path);
    return viaInternal([&] { return ::access(p.c_str(), amode); });
}
int pxTruncate(void*, const char* path, off_t len) {
    const std::string p = lfsPath(path);
    return viaInternal([&] { return ::truncate(p.c_str(), len); });
}
int pxUtime(void*, const char* path, const struct utimbuf* t) {
    const std::string p = lfsPath(path);
    return viaInternal([&] { return ::utime(p.c_str(), t); });
}
DIR* pxOpendir(void*, const char* name) {
    const std::string p = lfsPath(name);
    DIR* in = viaInternal([&] { return ::opendir(p.c_str()); });
    if (!in)
        return nullptr;
    auto* d = new ProxyDir{};
    d->inner = in;
    return &d->base;
}
struct dirent* pxReaddir(void*, DIR* pd) {
    auto* d = reinterpret_cast<ProxyDir*>(pd);
    bool got = viaInternal([&] {
        struct dirent* e = ::readdir(d->inner);
        if (e)
            d->ent = *e;
        return e != nullptr;
    });
    return got ? &d->ent : nullptr;
}
long pxTelldir(void*, DIR* pd) {
    auto* d = reinterpret_cast<ProxyDir*>(pd);
    return viaInternal([&] { return ::telldir(d->inner); });
}
void pxSeekdir(void*, DIR* pd, long off) {
    auto* d = reinterpret_cast<ProxyDir*>(pd);
    viaInternal([&] {
        ::seekdir(d->inner, off);
        return 0;
    });
}
int pxClosedir(void*, DIR* pd) {
    auto* d = reinterpret_cast<ProxyDir*>(pd);
    const int r = viaInternal([&] { return ::closedir(d->inner); });
    delete d;
    return r;
}

void registerFlashProxy() {
    static esp_vfs_t v = {};
    v.flags = ESP_VFS_FLAG_CONTEXT_PTR;
    v.write_p = pxWrite;
    v.read_p = pxRead;
    v.pread_p = pxPread;
    v.pwrite_p = pxPwrite;
    v.lseek_p = pxLseek;
    v.open_p = pxOpen;
    v.close_p = pxClose;
    v.fstat_p = pxFstat;
    v.fsync_p = pxFsync;
    v.ftruncate_p = pxFtruncate;
    v.fcntl_p = pxFcntl;
    v.stat_p = pxStat;
    v.unlink_p = pxUnlink;
    v.rename_p = pxRename;
    v.mkdir_p = pxMkdir;
    v.rmdir_p = pxRmdir;
    v.access_p = pxAccess;
    v.truncate_p = pxTruncate;
    v.utime_p = pxUtime;
    v.opendir_p = pxOpendir;
    v.readdir_p = pxReaddir;
    v.telldir_p = pxTelldir;
    v.seekdir_p = pxSeekdir;
    v.closedir_p = pxClosedir;
    const esp_err_t e = esp_vfs_register(FLASH, &v, &v); // контекст не потрібен, але з CONTEXT_PTR має бути не NULL
    if (e != ESP_OK)
        os::log("[fs] flash proxy: %s\n", esp_err_to_name(e));
}

} // namespace

void begin() {
    flashOk = LittleFS.begin(true, LFS, 10, "spiffs");
    if (flashOk)
        registerFlashProxy();
    if (flashOk)
        os::log("[fs] flash: %s / %s\n", formatSize(LittleFS.usedBytes()).c_str(), formatSize(LittleFS.totalBytes()).c_str());
    else
        os::log("[fs] flash: LittleFS mount failed\n");
    mountSd();
    for (const char* d : {HOME, ETC}) { // уже є — помилка, не страшно
        const std::string r = real(d);
        if (volumeOf(r) && mounted(volumeOf(r)))
            ::mkdir(r.c_str(), 0777);
    }
}

namespace {
bool formatOnMount = false; // formatSd(): картку не змонтовано (немає FAT) — форматувати при монтуванні
}

bool mountSd() {
    Guard g;
    if (card)
        return true;
    if (raw)
        return false; // картка віддана USB
#if NILKA_SD_MMC || NILKA_SD_SPI
    esp_vfs_fat_sdmmc_mount_config_t mcfg = {};
    mcfg.format_if_mount_failed = formatOnMount;
    mcfg.max_files = 8;
    mcfg.allocation_unit_size = 16 * 1024;
    esp_err_t err;
    sdmmc_host_t host = sdHost();
#if NILKA_SD_MMC
    sdmmc_slot_config_t slot = sdSlot();
    err = esp_vfs_fat_sdmmc_mount(SD, &host, &slot, &mcfg, &card);
#else
    sdspi_device_config_t dev = sdDevice();
    err = esp_vfs_fat_sdspi_mount(SD, &host, &dev, &mcfg, &card);
#endif
    if (err != ESP_OK) {
        card = nullptr;
        os::log("[fs] sd: mount failed (%s)\n", esp_err_to_name(err));
        return false;
    }
    os::log("[fs] sd: %s, %s\n", card->cid.name, formatSize(uint64_t(card->csd.capacity) * card->csd.sector_size).c_str());
    return true;
#else
    return false;
#endif
}

bool formatSd() {
    bool ok;
    {
        Guard g;
        if (raw)
            return false;
        if (card) {
            ok = esp_vfs_fat_sdcard_format(SD, card) == ESP_OK;
        } else {
            formatOnMount = true;
            ok = mountSd();
            formatOnMount = false;
        }
    }
    os::log("[fs] sd: format %s\n", ok ? "ok" : "failed");
    if (ok)
        for (const char* d : {HOME, ETC}) {
            const std::string r = real(d);
            if (volumeOf(r) == SD)
                ::mkdir(r.c_str(), 0777);
        }
    return ok;
}

void unmountSd() {
    Guard g;
    if (!card)
        return;
    esp_vfs_fat_sdcard_unmount(SD, card);
    card = nullptr;
}

bool sdRawOpen() {
    Guard g;
    if (raw)
        return true;
#if NILKA_SD_MMC || NILKA_SD_SPI
    unmountSd(); // FAT і драйвер хоста — геть; далі сирий доступ
    sdmmc_host_t host = sdHost();
    esp_err_t err;
#if NILKA_SD_MMC
    sdmmc_slot_config_t slot = sdSlot();
    err = sdmmc_host_init();
    if (err == ESP_OK)
        err = sdmmc_host_init_slot(host.slot, &slot);
#else
    sdspi_device_config_t dev = sdDevice();
    sdspi_dev_handle_t h = 0;
    err = sdspi_host_init();
    if (err == ESP_OK || err == ESP_ERR_INVALID_STATE)
        err = sdspi_host_init_device(&dev, &h);
    host.slot = h;
#endif
    if (err == ESP_OK)
        err = sdmmc_card_init(&host, &rawCard);
    if (err != ESP_OK) {
        os::log("[fs] sd raw: %s\n", esp_err_to_name(err));
        return false;
    }
    raw = true;
    os::log("[fs] sd raw: %u sectors x %u\n", unsigned(rawCard.csd.capacity), unsigned(rawCard.csd.sector_size));
    return true;
#else
    return false;
#endif
}

uint32_t sdSectors() {
    return raw ? uint32_t(rawCard.csd.capacity) : 0;
}

uint32_t sdSectorSize() {
    return raw ? uint32_t(rawCard.csd.sector_size) : 0;
}

bool sdRead(void* buf, uint32_t sector, uint32_t count) {
    return raw && sdmmc_read_sectors(&rawCard, buf, sector, count) == ESP_OK;
}

bool sdWrite(const void* buf, uint32_t sector, uint32_t count) {
    return raw && sdmmc_write_sectors(&rawCard, buf, sector, count) == ESP_OK;
}

bool mounted(const char* root) {
    if (std::string(root) == PROC)
        return true;
    if (std::string(root) != FLASH && std::string(root) != SD) { // ціль bind — том її джерела
        if (!isMountPoint(root))
            return false;
        const char* v = volumeOf(root);
        return v && mounted(v);
    }
    if (std::string(root) == FLASH)
        return flashOk;
    if (std::string(root) == SD)
        return card != nullptr;
    return false;
}

bool info(const char* root, Info& out) {
    if (!mounted(root))
        return false;
    if (std::string(root) == FLASH) {
        os::runInternal([&] { // usedBytes обходить ФС — читає flash
            out.total = LittleFS.totalBytes();
            out.used = LittleFS.usedBytes();
        });
        return true;
    }
    uint64_t total = 0, free = 0;
    if (esp_vfs_fat_info(SD, &total, &free) != ESP_OK)
        return false;
    out.total = total;
    out.used = total - free;
    return true;
}

bool list(const std::string& dirPath, std::vector<Entry>& out) {
    {
        bool ok = false;
        if (virtualList(dirPath, out, ok))
            return ok;
    }
    out.clear();
    const std::string dir = real(dirPath);
    DIR* d = opendir(dir.c_str());
    if (!d)
        return false;
    while (dirent* e = readdir(d)) {
        if (e->d_name[0] == '.' && (e->d_name[1] == 0 || (e->d_name[1] == '.' && e->d_name[2] == 0)))
            continue;
        Entry en{e->d_name, e->d_type == DT_DIR, 0};
        if (!en.dir) {
            struct stat st;
            if (::stat(join(dir, en.name).c_str(), &st) == 0) {
                en.dir = S_ISDIR(st.st_mode);
                en.size = st.st_size;
            }
        }
        out.push_back(std::move(en));
    }
    closedir(d);
    addMountPoints(dirPath, out);
    sortEntries(out);
    return true;
}

bool stat(const std::string& path, Entry& out) {
    {
        bool ok = false;
        if (virtualStat(path, out, ok))
            return ok;
    }
    struct stat st;
    if (::stat(real(path).c_str(), &st) != 0)
        return false;
    out = {basename(path), S_ISDIR(st.st_mode), uint64_t(st.st_size)};
    return true;
}

FILE* open(const std::string& path, const char* mode) {
    {
        FILE* vf = nullptr;
        if (virtualOpen(path, mode, vf))
            return vf;
    }
    if (!writable(path, mode))
        return nullptr; // ro
    return fopen(real(path).c_str(), mode);
}

bool remove(const std::string& path) {
    if (!writable(path) || isMountPoint(path))
        return false;
    Entry e;
    if (!stat(path, e))
        return false;
    const std::string p = real(path);
    return (e.dir ? rmdir(p.c_str()) : unlink(p.c_str())) == 0;
}

bool mkdir(const std::string& path) {
    if (!writable(path))
        return false;
    return ::mkdir(real(path).c_str(), 0777) == 0;
}

bool rename(const std::string& from, const std::string& to) {
    if (!writable(from) || !writable(to) || isMountPoint(from))
        return false;
    return ::rename(real(from).c_str(), real(to).c_str()) == 0;
}

std::string native(const std::string& path) {
    return real(path);
}

} // namespace fs
} // namespace nilka

#endif // NILKA_SIM
