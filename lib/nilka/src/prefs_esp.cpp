#ifndef NILKA_SIM
#include "prefs.h"

#include <Preferences.h>
#include <nvs.h>
#include <stdlib.h>

#include "os.h"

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

os::RecursiveMutex& mtx() {
    static os::RecursiveMutex m;
    return m;
}

struct Session {
    Preferences p;
    bool ok;
    Session(const char* ns, bool readOnly) {
        mtx().lock();
        if (readOnly) {
            // Простору ще немає (особисті "u<uid>.*") — тихо: Preferences::begin друкує "nvs_open failed" у Serial
            nvs_handle_t h;
            if (nvs_open(ns, NVS_READONLY, &h) != ESP_OK) {
                ok = false;
                return;
            }
            nvs_close(h);
        }
        ok = p.begin(ns, readOnly);
    }
    ~Session() {
        if (ok)
            p.end();
        mtx().unlock();
    }
};

// NVS — це flash: з тасків зі стеком у PSRAM — через os::runInternal
template <class F>
auto internal(F f) -> decltype(f()) {
    decltype(f()) r{};
    os::runInternal([&] { r = f(); });
    return r;
}

} // namespace

std::string getString(const char* ns, const char* key, const char* def) {
    return internal([&]() -> std::string {
        Session s(ns, true); // read-only begin падає, якщо простору ще немає — тоді def
        if (!s.ok || !s.p.isKey(key))
            return def;
        return s.p.getString(key, def).c_str();
    });
}

bool putString(const char* ns, const char* key, const std::string& value) {
    if (!writable(ns))
        return false;
    return internal([&] {
        Session s(ns, false);
        return s.ok && s.p.putString(key, value.c_str()) == value.size();
    });
}

bool has(const char* ns, const char* key) {
    return internal([&] {
        Session s(ns, true);
        return s.ok && s.p.isKey(key);
    });
}

bool remove(const char* ns, const char* key) {
    if (!writable(ns))
        return false;
    return internal([&] {
        Session s(ns, false);
        return s.ok && s.p.remove(key);
    });
}

int getInt(const char* ns, const char* key, int def) {
    const std::string v = getString(ns, key, "");
    return v.empty() ? def : atoi(v.c_str());
}

bool putInt(const char* ns, const char* key, int value) {
    return putString(ns, key, std::to_string(value));
}

std::vector<Item> list(const char* ns) {
    std::vector<Item> items;
    std::vector<Item> found;
    os::runInternal([&] {
        mtx().lock();
        nvs_iterator_t it = nullptr;
        esp_err_t r = nvs_entry_find("nvs", ns, NVS_TYPE_ANY, &it);
        while (r == ESP_OK) {
            nvs_entry_info_t info;
            nvs_entry_info(it, &info);
            Item i{info.namespace_name, info.key, ""};
            if (info.type != NVS_TYPE_STR)
                i.value = "<binary>";
            found.push_back(i);
            r = nvs_entry_next(&it);
        }
        nvs_release_iterator(it);
        mtx().unlock();
    });
    for (Item& i : found) {
        if (i.value.empty())
            i.value = getString(i.ns.c_str(), i.key.c_str(), "");
        items.push_back(i);
    }
    return items;
}

bool clear(const char* ns) {
    if (!writable(ns))
        return false;
    return internal([&] {
        Session s(ns, false);
        return s.ok && s.p.clear();
    });
}

} // namespace prefs
} // namespace nilka

#endif // NILKA_SIM
