#ifdef NILKA_SIM
// ФС симулятора: "/flash/..." і "/sd/..." -> nilka_fs/flash і nilka_fs/sd у робочій папці.
#include <stdio.h>
#include <string.h>

#include <filesystem>
#include <system_error>

#include "../filesystem.h"
#include "../os.h"

namespace nilka {
namespace fs {

void sortEntries(std::vector<Entry>& v);

namespace {

namespace stdfs = std::filesystem;

const char* BASE = "nilka_fs";
bool sdOn = false;

bool under(const std::string& path, const char* root) {
    const size_t n = strlen(root);
    return path.compare(0, n, root) == 0 && (path.size() == n || path[n] == '/');
}

stdfs::path hostPath(const std::string& path) {
    if (under(path, ROM)) // вбудовані файли — папка rom/ репозиторію (симулятор запускається з кореня)
        return stdfs::u8path("rom") / stdfs::u8path(path.size() > 5 ? path.substr(5) : std::string());
    stdfs::path p = stdfs::u8path(BASE);
    std::string rest = real(path);
    while (!rest.empty() && rest[0] == '/')
        rest.erase(0, 1);
    return p / stdfs::u8path(rest);
}

} // namespace

void begin() {
    std::error_code ec;
    stdfs::create_directories(hostPath(FLASH), ec);
    stdfs::create_directories(hostPath(SD), ec);
    sdOn = true;
    stdfs::create_directories(hostPath(home()), ec);
    stdfs::create_directories(hostPath(ETC), ec);
    os::log("[sim fs] %s\n", stdfs::absolute(BASE, ec).u8string().c_str());
}

bool mountSd() {
    sdOn = stdfs::is_directory(hostPath(SD));
    return sdOn;
}

bool formatSd() {
    std::error_code ec;
    for (auto& e : stdfs::directory_iterator(hostPath(SD), ec))
        stdfs::remove_all(e.path(), ec);
    sdOn = true;
    stdfs::create_directories(hostPath(real(HOME)), ec);
    stdfs::create_directories(hostPath(real(ETC)), ec);
    return true;
}

void unmountSd() {
    sdOn = false;
}

// Режиму USB-флешки в симуляторі немає (SD — папка на ПК)
bool sdRawOpen() {
    return false;
}
uint32_t sdSectors() {
    return 0;
}
uint32_t sdSectorSize() {
    return 0;
}
bool sdRead(void*, uint32_t, uint32_t) {
    return false;
}
bool sdWrite(const void*, uint32_t, uint32_t) {
    return false;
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
    if (std::string(root) == SD)
        return sdOn;
    return std::string(root) == FLASH;
}

bool info(const char* root, Info& out) {
    if (!mounted(root))
        return false;
    std::error_code ec;
    // Ємність «пристрою» умовна: flash 3.4 MB, SD — вільне місце диска
    uint64_t used = 0;
    for (auto& e : stdfs::recursive_directory_iterator(hostPath(root), ec))
        if (e.is_regular_file(ec))
            used += e.file_size(ec);
    if (std::string(root) == FLASH) {
        out.total = 0x360000;
    } else {
        const stdfs::space_info s = stdfs::space(hostPath(root), ec);
        out.total = ec ? used : used + s.available;
    }
    out.used = used;
    return true;
}

bool list(const std::string& dir, std::vector<Entry>& out) {
    {
        bool ok = false;
        if (virtualList(dir, out, ok))
            return ok;
    }
    out.clear();
    if (!writable(dir, "r")) // чужа домашня папка тощо — і список теж
        return false;
    if (under(real(dir), SD) && !sdOn)
        return false;
    std::error_code ec;
    stdfs::directory_iterator it(hostPath(dir), ec);
    if (ec)
        return false;
    for (auto& e : it) {
        const bool d = e.is_directory(ec);
        out.push_back({e.path().filename().u8string(), d, d ? 0 : uint64_t(e.file_size(ec))});
    }
    addMountPoints(dir, out);
    sortEntries(out);
    return true;
}

bool stat(const std::string& path, Entry& out) {
    {
        bool ok = false;
        if (virtualStat(path, out, ok))
            return ok;
    }
    std::error_code ec;
    const stdfs::path p = hostPath(path);
    if (!stdfs::exists(p, ec))
        return false;
    const bool d = stdfs::is_directory(p, ec);
    out = {basename(path), d, d ? 0 : uint64_t(stdfs::file_size(p, ec))};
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
    return _wfopen(hostPath(path).wstring().c_str(), stdfs::path(mode).wstring().c_str());
}

bool remove(const std::string& path) {
    if (!writable(path) || isMountPoint(path))
        return false;
    std::error_code ec;
    return stdfs::remove(hostPath(path), ec);
}

bool mkdir(const std::string& path) {
    if (!writable(path))
        return false;
    std::error_code ec;
    return stdfs::create_directory(hostPath(path), ec);
}

WriteBatch::WriteBatch() {}
bool WriteBatch::finish() {
    return true;
}

bool rename(const std::string& from, const std::string& to) {
    if (!writable(from) || !writable(to) || isMountPoint(from))
        return false;
    std::error_code ec;
    stdfs::rename(hostPath(from), hostPath(to), ec);
    return !ec;
}

std::string native(const std::string& path) {
    return hostPath(path).u8string();
}

} // namespace fs
} // namespace nilka

#endif // NILKA_SIM
