#ifdef NILKA_SIM
// Налаштування симулятора: рядки «простір<TAB>ключ<TAB>значення» у nilka_prefs.txt (робоча папка).
#include <fstream>
#include <map>
#include <mutex>
#include <stdlib.h>

#include "../prefs.h"
#include "../os.h"

namespace nilka {
namespace prefs {

bool writable(const char* ns) {
    const int u = os::uid();
    if (u == 0)
        return true;
    const std::string own = "u" + std::to_string(u) + ".";
    if (ns && std::string(ns).compare(0, own.size(), own) == 0)
        return true;
    return os::requireRoot((std::string("prefs ") + (ns ? ns : "")).c_str());
}

namespace {

const char* FILE_NAME = "nilka_prefs.txt";

std::mutex mtx;
std::map<std::string, std::string> data; // "ns\tkey" -> value
bool loaded = false;

std::string k(const char* ns, const char* key) {
    return std::string(ns) + '\t' + key;
}

// Значення може містити будь-що, крім \n і \t — їх екрануємо
std::string escape(const std::string& s) {
    std::string r;
    for (char c : s) {
        if (c == '\\')
            r += "\\\\";
        else if (c == '\n')
            r += "\\n";
        else if (c == '\t')
            r += "\\t";
        else
            r += c;
    }
    return r;
}

std::string unescape(const std::string& s) {
    std::string r;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            const char c = s[++i];
            r += c == 'n' ? '\n' : (c == 't' ? '\t' : c);
        } else {
            r += s[i];
        }
    }
    return r;
}

void load() {
    if (loaded)
        return;
    loaded = true;
    std::ifstream f(FILE_NAME);
    std::string line;
    while (std::getline(f, line)) {
        const size_t a = line.find('\t');
        const size_t b = a == std::string::npos ? a : line.find('\t', a + 1);
        if (b == std::string::npos)
            continue;
        data[line.substr(0, b)] = unescape(line.substr(b + 1));
    }
}

void save() {
    std::ofstream f(FILE_NAME, std::ios::trunc);
    for (auto& kv : data)
        f << kv.first << '\t' << escape(kv.second) << '\n';
}

} // namespace

std::string getString(const char* ns, const char* key, const char* def) {
    std::lock_guard<std::mutex> l(mtx);
    load();
    auto it = data.find(k(ns, key));
    return it == data.end() ? def : it->second;
}

bool putString(const char* ns, const char* key, const std::string& value) {
    if (!writable(ns))
        return false;
    std::lock_guard<std::mutex> l(mtx);
    load();
    data[k(ns, key)] = value;
    save();
    return true;
}

std::vector<Item> list(const char* ns) {
    std::lock_guard<std::mutex> l(mtx);
    load();
    std::vector<Item> items;
    for (auto& kv : data) {
        const size_t t = kv.first.find('\t');
        Item i{kv.first.substr(0, t), kv.first.substr(t + 1), kv.second};
        if (!ns || i.ns == ns)
            items.push_back(i);
    }
    return items;
}

bool clear(const char* ns) {
    if (!writable(ns))
        return false;
    std::lock_guard<std::mutex> l(mtx);
    load();
    const std::string pre = std::string(ns) + '\t';
    for (auto it = data.begin(); it != data.end();)
        it = it->first.compare(0, pre.size(), pre) == 0 ? data.erase(it) : std::next(it);
    save();
    return true;
}

bool has(const char* ns, const char* key) {
    std::lock_guard<std::mutex> l(mtx);
    load();
    return data.count(k(ns, key)) != 0;
}

bool remove(const char* ns, const char* key) {
    if (!writable(ns))
        return false;
    std::lock_guard<std::mutex> l(mtx);
    load();
    const bool erased = data.erase(k(ns, key)) != 0;
    if (erased)
        save();
    return erased;
}

int getInt(const char* ns, const char* key, int def) {
    const std::string v = getString(ns, key, "");
    return v.empty() ? def : atoi(v.c_str());
}

bool putInt(const char* ns, const char* key, int value) {
    return putString(ns, key, std::to_string(value));
}

} // namespace prefs
} // namespace nilka

#endif // NILKA_SIM
