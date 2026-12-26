// Плата без екрана (без NILKA_HAS_DISPLAY): замість LVGL-порту, повідомлень, скріншотів і Lua display — заглушки.
// UI-файли виключені з збірки (build_src_filter у platformio.ini), сюди — лише те, що кличе ядро.
#include <nilka.h>

#if !NILKA_HAS_DISPLAY

#include <lua.hpp>

#include "system/notify.h"
#include "system/sounds.h"
#include "system/screenshot.h"
#include "system/ui.h"
#include "system/lua/runtime.h"

namespace ui {

namespace {
nilka::os::RecursiveMutex& mutex() {
    static nilka::os::RecursiveMutex m;
    return m;
}
} // namespace

bool lock(uint32_t timeoutMs) {
    return mutex().lock(timeoutMs);
}

void unlock() {
    mutex().unlock();
}

void post(std::function<void()> fn) {
    fn(); // LVGL-циклу немає: одразу
}

int rotation() {
    return 0;
}

void setRotation(int) {}

bool spinGestures() {
    return false;
}

void setSpinGestures(bool) {}

bool brightnessSupported() {
    return false;
}

int brightness() {
    return 100;
}

void setBrightness(int, bool) {}

void notify(const std::string& text, uint32_t, NotifyKind kind) {
    nilka::os::log("[notify] %s\n", text.c_str());
    if (kind != NotifyKind::Silent)
        sounds::play(kind == NotifyKind::Error ? sounds::Event::Error : sounds::Event::Notify);
}

bool notifyActive() {
    return false;
}

bool screenshotPng(std::vector<uint8_t>&) {
    return false;
}

std::string screenshot(const std::string&, std::string* err) {
    if (err)
        *err = "no screen on this device";
    return "";
}

} // namespace ui

namespace luart {

// display / controller / image: будь-яка функція — помилка «немає екрана» (Keira-обгортки над display.* лишаються
// працездатними як таблиця); width/height 0, available false
static void openDisplay(lua_State* L) {
    static const char* const names[] = {"display", "controller", "image"};
    for (const char* name : names) {
        lua_newtable(L);
        lua_pushboolean(L, 0);
        lua_setfield(L, -2, "available");
        if (name == names[0]) {
            lua_pushinteger(L, 0);
            lua_setfield(L, -2, "width");
            lua_pushinteger(L, 0);
            lua_setfield(L, -2, "height");
            lua_pushboolean(L, 0);
            lua_setfield(L, -2, "round");
        }
        lua_createtable(L, 0, 1);
        lua_pushcfunction(L, [](lua_State* L) -> int {
            lua_pushcfunction(L, [](lua_State* L) -> int { return luaL_error(L, "no screen on this device"); });
            return 1;
        });
        lua_setfield(L, -2, "__index");
        lua_setmetatable(L, -2);
        lua_setglobal(L, name);
    }
}

void setCanvas(lua_State* L) {
    lua_pop(L, 1);
}
void takeCanvas(lua_State* L) {
    lua_pushboolean(L, 0);
}
void closeCanvas(lua_State* L) {
    lua_pop(L, 1);
}

extern const Module DISPLAY_MODULES[];
const Module DISPLAY_MODULES[] = {
    {"display", openDisplay},
    {"controller", openDisplay},
    {"image", openDisplay},
    {nullptr, nullptr},
};

} // namespace luart

#endif
