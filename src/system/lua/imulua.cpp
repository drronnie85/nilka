// Lua: датчик руху (lib/nilka/src/imu.h). imu.available — чи є він на пристрої.
//   imu.open() -> m | nil, err    m:read() -> ax, ay, az (g), gx, gy, gz (градуси/с); m:tilt() -> x, y (градуси: нахил праворуч і до
//                                 себе — додатні); m:steps() -> кроків від open; m:close(). Датчик працює, поки відкритий.
#include <lua.hpp>
#include <nilka.h>

#include <cmath>

#include "runtime.h"

namespace luart {

namespace {

namespace imu = nilka::imu;
const char* IMU = "nilka.imu";

struct Handle {
    bool open;
    uint32_t steps0;
};

Handle* handle(lua_State* L) {
    auto* h = static_cast<Handle*>(luaL_checkudata(L, 1, IMU));
    if (!h->open)
        luaL_error(L, "motion sensor is closed");
    return h;
}

int fail(lua_State* L, const char* err) {
    lua_pushnil(L);
    lua_pushstring(L, err);
    return 2;
}

int i_open(lua_State* L) {
    auto* h = static_cast<Handle*>(lua_newuserdatauv(L, sizeof(Handle), 0));
    h->open = false;
    luaL_setmetatable(L, IMU);
    if (!imu::available())
        return fail(L, "no motion sensor on this device");
    if (!imu::acquire())
        return fail(L, "motion sensor does not respond");
    h->open = true;
    h->steps0 = imu::steps();
    return 1;
}

int m_read(lua_State* L) {
    handle(L);
    imu::Sample s;
    if (!imu::read(s))
        return fail(L, "motion sensor does not respond");
    for (const float v : {s.ax, s.ay, s.az, s.gx, s.gy, s.gz})
        lua_pushnumber(L, v);
    return 6;
}

int m_tilt(lua_State* L) {
    handle(L);
    imu::Sample s;
    if (!imu::read(s))
        return fail(L, "motion sensor does not respond");
    constexpr float DEG = 57.29578f;
    lua_pushnumber(L, atan2f(-s.ax, sqrtf(s.ay * s.ay + s.az * s.az)) * DEG);
    lua_pushnumber(L, atan2f(s.ay, sqrtf(s.ax * s.ax + s.az * s.az)) * DEG);
    return 2;
}

int m_steps(lua_State* L) {
    const Handle* h = handle(L);
    lua_pushinteger(L, lua_Integer((imu::steps() - h->steps0) & 0xFFFF));
    return 1;
}

int m_close(lua_State* L) {
    auto* h = static_cast<Handle*>(luaL_checkudata(L, 1, IMU));
    if (h->open)
        imu::release();
    h->open = false;
    return 0;
}

void openImu(lua_State* L) {
    static const luaL_Reg m[] = {{"read", m_read}, {"tilt", m_tilt}, {"steps", m_steps}, {"close", m_close}, {nullptr, nullptr}};
    luaL_newmetatable(L, IMU);
    lua_newtable(L);
    luaL_setfuncs(L, m, 0);
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, m_close);
    lua_setfield(L, -2, "__gc");
    lua_pop(L, 1);
    lua_createtable(L, 0, 2);
    lua_pushcfunction(L, i_open);
    lua_setfield(L, -2, "open");
    lua_pushboolean(L, imu::available());
    lua_setfield(L, -2, "available");
    lua_setglobal(L, "imu");
}

} // namespace

extern const Module IMU_MODULES[];
const Module IMU_MODULES[] = {
    {"imu", openImu},
    {nullptr, nullptr},
};

} // namespace luart
