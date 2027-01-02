#ifndef NILKA_SIM
#include "config.h" // NILKA_SD_* — до умовних include нижче

#include <LittleFS.h>
#include <dirent.h>
#include <errno.h>
#include <esp_vfs.h>
#include <esp_vfs_fat.h>
#include <fcntl.h>
#include <string.h>
#include <utime.h>
#include <algorithm>
#include <esp_heap_caps.h>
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
#if NILKA_SD_MMC || NILKA_SD_SPI
#include "sdcache.h"
#endif

namespace nilka {
namespace fs {

void sortEntries(std::vector<Entry>& v);

namespace {

bool flashOk = false;
sdmmc_card_t* card = nullptr;
sdmmc_card_t rawCard; // режим USB-флешки
bool raw = false;

// Буфери файлів лежать у PSRAM, а такі драйвер картки передає через тимчасовий DMA-буфер — типово по ОДНОМУ сектору
// (запис ~200 КБ/с). Секторів за раз (8 КБ внутрішньої RAM на час передачі; без PSRAM — 1 КБ сталих):
constexpr size_t SD_CHUNK = NILKA_LITE ? 2 : 16;
// Буфер stdio: типовий — сотні байтів, кожне скидання — окремий запис на картку
constexpr size_t FILE_BUF = NILKA_LITE ? 1024 : 8192; // без PSRAM 8 КБ одним блоком на кожен відкритий файл — задорого

#if NILKA_SD_MMC
sdmmc_host_t sdHost() {
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.max_freq_khz = SDMMC_FREQ_HIGHSPEED;
    host.unaligned_multi_block_rw_max_chunk_size = SD_CHUNK;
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
#ifdef NILKA_SD_SCK // своя шина (SPI3)
constexpr spi_host_device_t SD_SPI = SPI3_HOST;

void sdBus() {
    static bool done = false;
    if (done)
        return;
    spi_bus_config_t bus = {};
    bus.sclk_io_num = NILKA_SD_SCK;
    bus.mosi_io_num = NILKA_SD_MOSI;
    bus.miso_io_num = NILKA_SD_MISO;
    bus.quadwp_io_num = -1;
    bus.quadhd_io_num = -1;
    const esp_err_t err = spi_bus_initialize(SD_SPI, &bus, SPI_DMA_CH_AUTO);
    done = err == ESP_OK;
    if (!done)
        os::log("[fs] sd: SPI bus failed (%s)\n", esp_err_to_name(err));
}
#else // шину SPI2 вже ініціалізував дисплей — лише додаємо пристрій
constexpr spi_host_device_t SD_SPI = SPI2_HOST;

void sdBus() {
}
#endif

sdmmc_host_t sdHost() {
    sdBus();
    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SD_SPI;
    host.unaligned_multi_block_rw_max_chunk_size = SD_CHUNK;
#if NILKA_LITE
    // Свій буфер назавжди: тимчасового в мить, коли купа порожня, немає — і читання зривається («corrupt data» у pkg)
    static void* buffer = heap_caps_malloc(SD_CHUNK * 512, MALLOC_CAP_DMA);
    host.dma_aligned_buffer = buffer;
#endif
    return host;
}

sdspi_device_config_t sdDevice() {
    sdspi_device_config_t dev = SDSPI_DEVICE_CONFIG_DEFAULT();
    dev.host_id = SD_SPI;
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

// ---- /rom: вбудовані файли (setRom) через той самий проксі ----
// Окремий VFS не можна: у ядрі лише CONFIG_VFS_MAX_COUNT = 8 слотів, дев'ятий ламав реєстрацію сокетів lwip.
// real("/rom/x") = "/flash/.rom/x" -> проксі бачить "/.rom/x" і віддає з rodata (без runInternal: це не LittleFS).
const char* const ROM_DIR = "/.rom";
const RomFile* romFiles = nullptr;
size_t romCount = 0;
RomUnpack romUnpack = nullptr;
constexpr int ROM_FD_BASE = 96; // локальні fd проксі: LittleFS дає глобальні (< MAX_FDS 64), наші — 96..111
constexpr int ROM_FDS = 16;
struct RomFd {
    const RomFile* file = nullptr;
    uint8_t* own = nullptr; // розпаковане (без head), звільняється при закритті
    size_t pos = 0;
};
RomFd romFds[ROM_FDS];

// Шлях проксі -> шлях усередині /rom ("" — корінь); false — не /rom. Збірка без вмісту /rom (NILKA_NO_ROM, romCount 0):
// /flash/.rom — звичайна тека LittleFS (uploadfs з data/.rom), тож віддаємо її LittleFS
bool romPath(const char* p, std::string& out) {
    if (!romCount)
        return false;
    const size_t n = strlen(ROM_DIR);
    if (strncmp(p, ROM_DIR, n) != 0 || (p[n] != 0 && p[n] != '/'))
        return false;
    out = p + n;
    while (!out.empty() && out.back() == '/')
        out.pop_back();
    return true;
}

const RomFile* romFind(const std::string& p) {
    for (size_t i = 0; i < romCount; i++)
        if (p == romFiles[i].path)
            return &romFiles[i];
    return nullptr;
}

} // namespace
const RomFile* romFile(const std::string& path) {
    for (const char* root : {"/rom/", "/flash/.rom/"}) {
        const size_t n = strlen(root);
        if (path.compare(0, n, root) == 0)
            return romFind(path.substr(n - 1));
    }
    return nullptr;
}
namespace {

bool romIsDir(const std::string& p) {
    if (p.empty())
        return true;
    for (size_t i = 0; i < romCount; i++)
        if (strncmp(romFiles[i].path, p.c_str(), p.size()) == 0 && romFiles[i].path[p.size()] == '/')
            return true;
    return false;
}

RomFd* romFd(int fd) {
    const int i = fd - ROM_FD_BASE;
    return i >= 0 && i < ROM_FDS && romFds[i].file ? &romFds[i] : nullptr;
}

bool isRomFd(int fd) {
    return fd >= ROM_FD_BASE && fd < ROM_FD_BASE + ROM_FDS;
}

int romErr(int e) {
    errno = e;
    return -1;
}

void romStat(struct stat* st, bool dir, size_t size) {
    memset(st, 0, sizeof(*st));
    st->st_mode = dir ? (S_IFDIR | 0555) : (S_IFREG | 0444);
    st->st_size = off_t(size);
}

int romOpen(const std::string& p, int flags) {
    if ((flags & O_ACCMODE) != O_RDONLY || (flags & (O_CREAT | O_TRUNC | O_APPEND)))
        return romErr(EROFS);
    const RomFile* f = romFind(p);
    if (!f)
        return romErr(romIsDir(p) ? EISDIR : ENOENT);
    Guard g;
    for (RomFd& r : romFds)
        if (!r.file) {
            r = {f, nullptr, 0};
            return ROM_FD_BASE + int(&r - romFds);
        }
    return romErr(ENFILE);
}

// Стиснене — розпакувати цілком (файли /rom — до десятків КБ), поза м'ютексом. Той самий fd водночас читає лише один таск
int romUnpacked(int fd, const RomFile* f) {
    const size_t n = f->size - f->head;
    auto* own = static_cast<uint8_t*>(os::reallocLarge(nullptr, n ? n : 1));
    if (!own)
        return ENOMEM;
    if (!romUnpack || !romUnpack(*f, own)) {
        os::reallocLarge(own, 0);
        os::log("[rom] %s: can't unpack\n", f->path);
        return EIO;
    }
    Guard g;
    RomFd* r = romFd(fd);
    if (r && r->file == f && !r->own)
        r->own = own;
    else
        os::reallocLarge(own, 0);
    return 0;
}

ssize_t romRead(int fd, void* dst, size_t n, off_t at) { // at < 0 — з поточної позиції
    for (;;) {
        const RomFile* file;
        {
            Guard g;
            RomFd* f = romFd(fd);
            if (!f)
                return romErr(EBADF);
            file = f->file;
            const size_t pos = at < 0 ? f->pos : size_t(at);
            const size_t plain = file->packed ? file->head : file->size; // скільки є без розпаковування
            const size_t end = pos < plain ? plain : file->size;
            n = pos < end ? std::min(n, end - pos) : 0;
            if (!n || pos < plain || f->own) {
                if (n)
                    memcpy(dst, pos < plain ? file->data + pos : f->own + (pos - plain), n);
                if (at < 0)
                    f->pos += n;
                return ssize_t(n);
            }
        }
        if (const int e = romUnpacked(fd, file))
            return romErr(e);
    }
}

struct RomDirData {
    std::vector<std::pair<std::string, bool>> items; // ім'я, папка
    size_t next = 0;
};

RomDirData* romOpendir(const std::string& p) {
    if (romFind(p) || !romIsDir(p)) {
        errno = romFind(p) ? ENOTDIR : ENOENT;
        return nullptr;
    }
    auto* d = new RomDirData;
    const std::string pre = p + "/";
    for (size_t i = 0; i < romCount; i++) {
        const char* path = romFiles[i].path;
        if (strncmp(path, pre.c_str(), pre.size()) != 0)
            continue;
        const char* rest = path + pre.size();
        const char* slash = strchr(rest, '/');
        const std::string n = slash ? std::string(rest, slash) : std::string(rest);
        bool have = false;
        for (const auto& it : d->items)
            have = have || it.first == n;
        if (!have)
            d->items.push_back({n, slash != nullptr});
    }
    return d;
}

struct ProxyDir {
    DIR base; // перше поле: VFS заповнює dd_vfs_idx
    DIR* inner; // LittleFS або nullptr (/rom)
    RomDirData* rom;
    struct dirent ent;
};

ssize_t pxWrite(void*, int fd, const void* d, size_t n) {
    if (isRomFd(fd))
        return romErr(EROFS);
    return viaInternal([&] { return ::write(fd, d, n); });
}
ssize_t pxRead(void*, int fd, void* d, size_t n) {
    if (isRomFd(fd))
        return romRead(fd, d, n, -1);
    return viaInternal([&] { return ::read(fd, d, n); });
}
ssize_t pxPread(void*, int fd, void* d, size_t n, off_t off) {
    if (isRomFd(fd))
        return off < 0 ? romErr(EINVAL) : romRead(fd, d, n, off);
    return viaInternal([&] { return ::pread(fd, d, n, off); });
}
ssize_t pxPwrite(void*, int fd, const void* d, size_t n, off_t off) {
    if (isRomFd(fd))
        return romErr(EROFS);
    return viaInternal([&] { return ::pwrite(fd, d, n, off); });
}
off_t pxLseek(void*, int fd, off_t off, int mode) {
    if (isRomFd(fd)) {
        Guard g;
        RomFd* f = romFd(fd);
        if (!f)
            return romErr(EBADF);
        const off_t base = mode == SEEK_SET ? 0 : mode == SEEK_CUR ? off_t(f->pos) : off_t(f->file->size);
        if ((mode != SEEK_SET && mode != SEEK_CUR && mode != SEEK_END) || base + off < 0)
            return romErr(EINVAL);
        f->pos = size_t(base + off);
        return off_t(f->pos);
    }
    return viaInternal([&] { return ::lseek(fd, off, mode); });
}
int pxOpen(void*, const char* path, int flags, int mode) {
    std::string r;
    if (romPath(path, r))
        return romOpen(r, flags);
    const std::string p = lfsPath(path);
    return viaInternal([&] { return ::open(p.c_str(), flags, mode); });
}
int pxClose(void*, int fd) {
    if (isRomFd(fd)) {
        Guard g;
        RomFd* f = romFd(fd);
        if (!f)
            return romErr(EBADF);
        os::reallocLarge(f->own, 0);
        *f = RomFd{};
        return 0;
    }
    return viaInternal([&] { return ::close(fd); });
}
int pxFstat(void*, int fd, struct stat* st) {
    if (isRomFd(fd)) {
        Guard g;
        RomFd* f = romFd(fd);
        if (!f)
            return romErr(EBADF);
        romStat(st, false, f->file->size);
        return 0;
    }
    return viaInternal([&] { return ::fstat(fd, st); });
}
int pxFsync(void*, int fd) {
    if (isRomFd(fd))
        return 0;
    return viaInternal([&] { return ::fsync(fd); });
}
int pxFtruncate(void*, int fd, off_t len) {
    if (isRomFd(fd))
        return romErr(EROFS);
    return viaInternal([&] { return ::ftruncate(fd, len); });
}
int pxFcntl(void*, int fd, int cmd, int arg) {
    if (isRomFd(fd))
        return cmd == F_GETFL ? O_RDONLY : 0;
    return viaInternal([&] { return ::fcntl(fd, cmd, arg); });
}
int pxStat(void*, const char* path, struct stat* st) {
    std::string r;
    if (romPath(path, r)) {
        if (const RomFile* f = romFind(r)) {
            romStat(st, false, f->size);
            return 0;
        }
        if (!romIsDir(r))
            return romErr(ENOENT);
        romStat(st, true, 0);
        return 0;
    }
    const std::string p = lfsPath(path);
    return viaInternal([&] { return ::stat(p.c_str(), st); });
}
int pxUnlink(void*, const char* path) {
    std::string r;
    if (romPath(path, r))
        return romErr(EROFS);
    const std::string p = lfsPath(path);
    return viaInternal([&] { return ::unlink(p.c_str()); });
}
int pxRename(void*, const char* a, const char* b) {
    std::string r;
    if (romPath(a, r) || romPath(b, r))
        return romErr(EROFS);
    const std::string pa = lfsPath(a), pb = lfsPath(b);
    return viaInternal([&] { return ::rename(pa.c_str(), pb.c_str()); });
}
int pxMkdir(void*, const char* path, mode_t mode) {
    std::string r;
    if (romPath(path, r))
        return romErr(EROFS);
    const std::string p = lfsPath(path);
    return viaInternal([&] { return ::mkdir(p.c_str(), mode); });
}
int pxRmdir(void*, const char* path) {
    std::string r;
    if (romPath(path, r))
        return romErr(EROFS);
    const std::string p = lfsPath(path);
    return viaInternal([&] { return ::rmdir(p.c_str()); });
}
int pxAccess(void*, const char* path, int amode) {
    std::string r;
    if (romPath(path, r)) {
        if (!romFind(r) && !romIsDir(r))
            return romErr(ENOENT);
        return (amode & W_OK) ? romErr(EROFS) : 0;
    }
    const std::string p = lfsPath(path);
    return viaInternal([&] { return ::access(p.c_str(), amode); });
}
int pxTruncate(void*, const char* path, off_t len) {
    std::string r;
    if (romPath(path, r))
        return romErr(EROFS);
    const std::string p = lfsPath(path);
    return viaInternal([&] { return ::truncate(p.c_str(), len); });
}
int pxUtime(void*, const char* path, const struct utimbuf* t) {
    std::string r;
    if (romPath(path, r))
        return romErr(EROFS);
    const std::string p = lfsPath(path);
    return viaInternal([&] { return ::utime(p.c_str(), t); });
}
DIR* pxOpendir(void*, const char* name) {
    std::string r;
    if (romPath(name, r)) {
        RomDirData* rd = romOpendir(r);
        if (!rd)
            return nullptr;
        auto* d = new ProxyDir{};
        d->rom = rd;
        return &d->base;
    }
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
    if (d->rom) {
        if (d->rom->next >= d->rom->items.size())
            return nullptr;
        const auto& it = d->rom->items[d->rom->next++];
        memset(&d->ent, 0, sizeof(d->ent));
        strlcpy(d->ent.d_name, it.first.c_str(), sizeof(d->ent.d_name));
        d->ent.d_type = it.second ? DT_DIR : DT_REG;
        return &d->ent;
    }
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
    if (d->rom)
        return long(d->rom->next);
    return viaInternal([&] { return ::telldir(d->inner); });
}
void pxSeekdir(void*, DIR* pd, long off) {
    auto* d = reinterpret_cast<ProxyDir*>(pd);
    if (d->rom) {
        d->rom->next = off < 0 ? 0 : size_t(off);
        return;
    }
    viaInternal([&] {
        ::seekdir(d->inner, off);
        return 0;
    });
}
int pxClosedir(void*, DIR* pd) {
    auto* d = reinterpret_cast<ProxyDir*>(pd);
    if (d->rom) {
        delete d->rom;
        delete d;
        return 0;
    }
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

void setRom(const RomFile* files, size_t count, RomUnpack unpack) {
    romFiles = files;
    romCount = count;
    romUnpack = unpack;
}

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
    sdCacheAttach(card);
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
#if NILKA_SD_MMC || NILKA_SD_SPI
            sdCacheDrop(false);
#endif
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
#if NILKA_SD_MMC || NILKA_SD_SPI
    sdCacheDrop(true);
#endif
    esp_vfs_fat_sdcard_unmount(SD, card);
    card = nullptr;
}

bool sdRawOpen() {
    Guard g;
    if (raw)
        return true;
#if NILKA_SD_MMC || NILKA_SD_SPI
    if (card) {
        // Інші таски (syslogd, cron, Lua) можуть саме зараз бути всередині FAT, а відмонтування звільняє її структури:
        // спершу /sd зникає для нових викликів, початі встигають завершитись. (Назад не монтується — лише перезапуск.)
        esp_vfs_unregister(SD);
        os::sleepMs(500);
    }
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
    if (std::string(root) == PROC || std::string(root) == SYS || std::string(root) == DEV || std::string(root) == ROM)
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
    if (!writable(dirPath, "r")) // чужа домашня папка тощо — і список теж
        return false;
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
    FILE* f = fopen(real(path).c_str(), mode);
    if (f)
        setvbuf(f, nullptr, _IOFBF, FILE_BUF);
    return f;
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
