#include "luadata.h"

#include <stdlib.h>

#include <nilka.h>

namespace fs = nilka::fs;

namespace luadata {

namespace {

constexpr size_t MAX_FILE = 16384;

void* luaAlloc(void*, void* p, size_t, size_t n) {
    if (n == 0) {
        free(p);
        return nullptr;
    }
    return nilka::os::reallocLarge(p, n);
}

void stepLimit(lua_State* L, lua_Debug*) {
    luaL_error(L, "too long");
}

bool readText(const std::string& path, std::string& out) {
    FILE* f = fs::open(path, "rb");
    if (!f)
        return false;
    char buf[512];
    size_t n;
    out.clear();
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0 && out.size() < MAX_FILE)
        out.append(buf, n);
    fs::close(f);
    return true;
}

} // namespace

std::string field(lua_State* L, const char* key) {
    lua_getfield(L, -1, key);
    std::string s = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "";
    lua_pop(L, 1);
    return s;
}

bool load(const std::string& path, lua_CFunction extract, void* out, std::string* err) {
    std::string code;
    if (!readText(path, code)) {
        if (err)
            *err = "can't read " + path;
        return false;
    }
    lua_State* L = lua_newstate(luaAlloc, nullptr);
    if (!L)
        return false;
    luaL_requiref(L, "_G", luaopen_base, 1); // потрібна лише для lua_pcall; оточення фрагмента — порожнє
    lua_settop(L, 0);
    lua_sethook(L, stepLimit, LUA_MASKCOUNT, 100000);
    bool ok = false;
    const std::string chunk = "=" + fs::basename(path);
    if (luaL_loadbufferx(L, code.data(), code.size(), chunk.c_str(), "t") == LUA_OK) {
        lua_newtable(L);
        lua_setupvalue(L, -2, 1); // _ENV = {}
        if (lua_pcall(L, 0, 1, 0) == LUA_OK) {
            if (lua_istable(L, -1)) {
                lua_pushlightuserdata(L, out);
                lua_pushcclosure(L, extract, 1);
                lua_insert(L, -2);
                ok = lua_pcall(L, 1, 0, 0) == LUA_OK;
            } else {
                lua_pushstring(L, "the file must return a table");
            }
        }
    }
    if (!ok && err)
        *err = lua_isstring(L, -1) ? lua_tostring(L, -1) : "error in " + path;
    lua_close(L);
    return ok;
}

} // namespace luadata
