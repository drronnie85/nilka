// Спільне для ESP і симулятора: шляхи, сортування, розміри.
#include <ctype.h>

#include <algorithm>

#include "filesystem.h"

namespace nilka {
namespace fs {

bool removeAll(const std::string& path) {
    Entry e;
    if (!stat(path, e))
        return false;
    if (e.dir) {
        std::vector<Entry> items;
        list(path, items);
        for (const Entry& c : items)
            removeAll(join(path, c.name));
    }
    return remove(path);
}

std::string join(const std::string& dir, const std::string& name) {
    if (dir.empty())
        return name;
    if (dir.back() == '/')
        return dir + name;
    return dir + "/" + name;
}

std::string parent(const std::string& path) {
    const size_t p = path.find_last_of('/');
    if (p == std::string::npos || p == 0)
        return "/";
    return path.substr(0, p);
}

std::string basename(const std::string& path) {
    const size_t p = path.find_last_of('/');
    return p == std::string::npos ? path : path.substr(p + 1);
}

std::string formatSize(uint64_t b) {
    char buf[24];
    if (b < 1024)
        snprintf(buf, sizeof(buf), "%u B", unsigned(b));
    else if (b < 1024 * 1024)
        snprintf(buf, sizeof(buf), "%.1f KB", b / 1024.0);
    else if (b < 1024ull * 1024 * 1024)
        snprintf(buf, sizeof(buf), "%.1f MB", b / (1024.0 * 1024));
    else
        snprintf(buf, sizeof(buf), "%.2f GB", b / (1024.0 * 1024 * 1024));
    return buf;
}

// Для list(): папки спершу, далі за іменем без регістру
void sortEntries(std::vector<Entry>& v) {
    std::sort(v.begin(), v.end(), [](const Entry& a, const Entry& b) {
        if (a.dir != b.dir)
            return a.dir;
        const size_t n = std::min(a.name.size(), b.name.size());
        for (size_t i = 0; i < n; i++) {
            const int ca = tolower(uint8_t(a.name[i])), cb = tolower(uint8_t(b.name[i]));
            if (ca != cb)
                return ca < cb;
        }
        return a.name.size() < b.name.size();
    });
}

} // namespace fs
} // namespace nilka
