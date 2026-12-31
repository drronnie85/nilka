#include "lang.h"

#include <nilka.h>

#include <mutex>

#include <lua.hpp>

#include "system/i18n.h"

namespace luart {

namespace {

namespace fs = nilka::fs;

struct Cached {
    uint64_t size = 0;
    std::map<std::string, std::string> map;
};

std::mutex& mtx() {
    static std::mutex m;
    return m;
}

std::map<std::string, Cached>& cache() {
    static std::map<std::string, Cached> c;
    return c;
}

void* langAlloc(void*, void* p, size_t, size_t n) {
    if (n == 0) {
        free(p);
        return nullptr;
    }
    return nilka::os::reallocLarge(p, n);
}

// Виконати файл у порожньому оточенні й забрати рядкові пари з поверненої таблиці
bool load(const std::string& path, std::map<std::string, std::string>& out) {
    lua_State* L = lua_newstate(langAlloc, nullptr);
    if (!L)
        return false;
    bool ok = false;
    const std::string native = fs::native(path);
    if (luaL_loadfilex(L, native.c_str(), "t") == LUA_OK) {
        lua_newtable(L); // _ENV — порожній: файл перекладу — лише дані
        lua_setupvalue(L, -2, 1);
        if (lua_pcall(L, 0, 1, 0) == LUA_OK && lua_istable(L, -1)) {
            lua_pushnil(L);
            while (lua_next(L, -2)) {
                if (lua_type(L, -2) == LUA_TSTRING && lua_type(L, -1) == LUA_TSTRING) {
                    size_t kn, vn;
                    const char* k = lua_tolstring(L, -2, &kn);
                    const char* v = lua_tolstring(L, -1, &vn);
                    out[std::string(k, kn)] = std::string(v, vn);
                }
                lua_pop(L, 1);
            }
            ok = true;
        }
    }
    if (!ok)
        nilka::os::log("[lang] %s: %s\n", path.c_str(), lua_isstring(L, -1) ? lua_tostring(L, -1) : "not a table");
    lua_close(L);
    return ok;
}

std::string baseName(const std::string& script) {
    std::string n = fs::basename(script);
    const size_t dot = n.rfind('.');
    if (dot != std::string::npos && dot > 0)
        n.resize(dot);
    return n;
}

} // namespace

const char* langCode() {
    return ui::language() == ui::Lang::Uk ? "uk" : "en";
}

std::string langFile(const std::string& script) {
    const std::string dir = fs::join(fs::parent(script), "lang");
    const std::string code = langCode();
    fs::Entry e;
    for (const std::string& p : {fs::join(dir, baseName(script) + "." + code + ".lua"), fs::join(dir, code + ".lua")})
        if (fs::stat(p, e) && !e.dir)
            return p;
    return "";
}

std::map<std::string, std::string> translations(const std::string& script) {
    const std::string path = langFile(script);
    if (path.empty())
        return {};
    fs::Entry e;
    fs::stat(path, e);
    {
        std::lock_guard<std::mutex> l(mtx());
        auto it = cache().find(path);
        if (it != cache().end() && it->second.size == e.size)
            return it->second.map;
    }
    Cached c;
    c.size = e.size;
    load(path, c.map);
    if (NILKA_LITE) // без PSRAM кеш (~8 КБ на застосунок) задорогий
        return std::move(c.map);
    std::lock_guard<std::mutex> l(mtx());
    cache()[path] = c;
    return c.map;
}

std::string translate(const std::string& script, const std::string& text) {
    if (text.empty())
        return text;
    const auto t = translations(script);
    auto it = t.find(text);
    return it == t.end() ? text : it->second;
}

} // namespace luart
