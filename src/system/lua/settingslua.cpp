// Особисті налаштування екрана для системних Lua-застосунків (rom/apps): статусбар, звук відгуку, шпалери.
// Значення — у ~/.config/nilka/<base>.conf користувача сеансу: писати може root або сам користувач сеансу.
//   statusbar.widgets() -> {{key, name, modes = {...}, mode}, ...}  (лише віджети цієї плати; "psram" — після "mem")
//   statusbar.set_mode(key, mode)                                  ("off" | "on" | "value" | "icon")
//   feedback.volume() / set_volume(0..100), feedback.vibro() / set_vibro(bool)
//   wallpaper.get() -> {mode, fit, color, image, script}; wallpaper.set{...} — змінені поля й перемалювати;
//   wallpaper.modes / fits / image_exts — списки значень
// І BT-колонка (є й без екрана): btaudio.available(), status(), devices(), scan(), connect(addr [, name]),
//   connect_last(), disconnect(), forget() (останні чотири — root)
#include "runtime.h"

#include <lua.hpp>
#include <nilka.h>

#include <string.h>

#include <string>
#include <vector>

namespace luart {
namespace {
namespace bt = nilka::btaudio;

int bt_available(lua_State* L) {
    lua_pushboolean(L, bt::available());
    return 1;
}

int bt_status(lua_State* L) {
    static const char* const STATES[] = {"idle", "connecting", "connected", "streaming"};
    const bt::State st = bt::state();
    char peer[24], name[72];
    {
        const std::string p = bt::peer(), n = bt::peerName();
        snprintf(peer, sizeof(peer), "%s", p.c_str());
        snprintf(name, sizeof(name), "%s", n.c_str());
    }
    lua_createtable(L, 0, 6);
    lua_pushstring(L, STATES[int(st)]);
    lua_setfield(L, -2, "state");
    lua_pushstring(L, bt::stateName(st)); // для показу: "Playing", "Not connected"...
    lua_setfield(L, -2, "state_name");
    lua_pushstring(L, peer);
    lua_setfield(L, -2, "peer");
    lua_pushstring(L, name);
    lua_setfield(L, -2, "peer_name");
    lua_pushboolean(L, bt::scanning());
    lua_setfield(L, -2, "scanning");
    lua_pushinteger(L, bt::revision());
    lua_setfield(L, -2, "revision");
    return 1;
}

void pushDevices(lua_State* L, const std::vector<bt::Device>& ds) {
    lua_createtable(L, int(ds.size()), 0);
    for (size_t i = 0; i < ds.size(); i++) {
        lua_createtable(L, 0, 3);
        lua_pushstring(L, ds[i].addr.c_str());
        lua_setfield(L, -2, "addr");
        lua_pushstring(L, ds[i].name == "?" ? "" : ds[i].name.c_str());
        lua_setfield(L, -2, "name");
        lua_pushinteger(L, ds[i].rssi);
        lua_setfield(L, -2, "rssi");
        lua_rawseti(L, -2, lua_Integer(i + 1));
    }
}

int bt_devices(lua_State* L) {
    auto* ds = new std::vector<bt::Device>(bt::devices()); // сирий вказівник: помилка Lua (longjmp) — лише витік
    pushDevices(L, *ds);
    delete ds;
    return 1;
}

int bt_scan(lua_State*) {
    bt::scan();
    return 0;
}

int bt_connect(lua_State* L) {
    const char* addr = luaL_checkstring(L, 1);
    const char* name = luaL_optstring(L, 2, "");
    bt::connect(addr, name);
    return 0;
}

int bt_connect_last(lua_State*) {
    bt::connectLast();
    return 0;
}

int bt_disconnect(lua_State*) {
    bt::disconnect();
    return 0;
}

int bt_forget(lua_State*) {
    bt::forget();
    return 0;
}

void openBtaudio(lua_State* L) {
    static const luaL_Reg fns[] = {
        {"available", bt_available}, {"status", bt_status},           {"devices", bt_devices},
        {"scan", bt_scan},           {"connect", bt_connect},         {"connect_last", bt_connect_last},
        {"disconnect", bt_disconnect}, {"forget", bt_forget},         {nullptr, nullptr},
    };
    luaL_newlib(L, fns);
    lua_setglobal(L, "btaudio");
}
} // namespace
} // namespace luart

#if NILKA_HAS_DISPLAY
#include "system/feedback.h"
#include "system/statusbar.h"
#include "system/ui.h"
#include "system/wallpaper.h"

namespace luart {
namespace {
namespace sb = ui::statusbar;
namespace wp = ui::wallpaper;

const char* const SB_KEYS[sb::WidgetCount] = {"mem", "fps", "clock", "ext", "net", "bt", "bat"};

void pushModes(lua_State* L, int count) {
    static const char* const two[] = {"off", "on"};
    static const char* const three[] = {"off", "value", "icon"}; // порядок перемикання в налаштуваннях
    lua_createtable(L, count, 0);
    for (int i = 0; i < count; i++) {
        lua_pushstring(L, count == 2 ? two[i] : three[i]);
        lua_rawseti(L, -2, i + 1);
    }
}

void pushWidget(lua_State* L, int n, const char* key, const char* name, int modes, const char* mode) {
    lua_createtable(L, 0, 4);
    lua_pushstring(L, key);
    lua_setfield(L, -2, "key");
    lua_pushstring(L, name);
    lua_setfield(L, -2, "name");
    pushModes(L, modes);
    lua_setfield(L, -2, "modes");
    lua_pushstring(L, mode);
    lua_setfield(L, -2, "mode");
    lua_rawseti(L, -2, n);
}

int sb_widgets(lua_State* L) {
    sb::Config c;
    {
        ui::Lock lock;
        c = sb::config();
    }
    lua_newtable(L);
    int n = 0;
    for (int w = 0; w < sb::WidgetCount; w++) {
        if (!sb::supported(sb::Widget(w)))
            continue;
        pushWidget(L, ++n, SB_KEYS[w], sb::widgetName(sb::Widget(w)), sb::modeCount(sb::Widget(w)),
                   sb::modeName(sb::Widget(w), c.modes[w]));
        if (w == sb::Memory && nilka::sys::totalPsram() > 0)
            pushWidget(L, ++n, "psram", "PSRAM", 2, c.psram ? "on" : "off");
    }
    return 1;
}

int sb_set_mode(lua_State* L) {
    const char* key = luaL_checkstring(L, 1);
    const char* mode = luaL_checkstring(L, 2);
    ui::Lock lock;
    sb::Config c = sb::config();
    if (!strcmp(key, "psram")) {
        c.psram = !strcmp(mode, "on");
    } else {
        int w = 0;
        while (w < sb::WidgetCount && strcmp(SB_KEYS[w], key))
            w++;
        if (w == sb::WidgetCount)
            return luaL_error(L, "unknown widget: %s", key);
        sb::Mode m = sb::Mode::Off;
        if (!strcmp(mode, "value"))
            m = sb::modeCount(sb::Widget(w)) == 3 ? sb::Mode::Value : sb::Mode::Icon;
        else if (!strcmp(mode, "icon") || !strcmp(mode, "on"))
            m = sb::Mode::Icon;
        else if (strcmp(mode, "off"))
            return luaL_error(L, "unknown mode: %s", mode);
        c.modes[w] = m;
    }
    sb::setConfig(c);
    return 0;
}

int fb_volume(lua_State* L) {
    lua_pushinteger(L, ui::feedback::volume());
    return 1;
}

int fb_set_volume(lua_State* L) {
    const int v = int(luaL_checkinteger(L, 1));
    ui::Lock lock;
    ui::feedback::setVolume(v < 0 ? 0 : v > 100 ? 100 : v);
    return 0;
}

int fb_vibro(lua_State* L) {
    lua_pushboolean(L, ui::feedback::vibro());
    return 1;
}

int fb_set_vibro(lua_State* L) {
    const bool on = lua_toboolean(L, 1);
    ui::Lock lock;
    ui::feedback::setVibro(on);
    return 0;
}

const char* const WP_MODES[] = {"none", "color", "image", "script", nullptr};
const char* const WP_FITS[] = {"center", "tile", "stretch", "fit", "fill", nullptr};

int wp_get(lua_State* L) {
    lua_createtable(L, 0, 5);
    lua_pushstring(L, WP_MODES[int(wp::mode())]);
    lua_setfield(L, -2, "mode");
    lua_pushstring(L, WP_FITS[int(wp::fit())]);
    lua_setfield(L, -2, "fit");
    lua_pushinteger(L, wp::color());
    lua_setfield(L, -2, "color");
    lua_pushstring(L, wp::imagePath().c_str());
    lua_setfield(L, -2, "image");
    lua_pushstring(L, wp::scriptPath().c_str());
    lua_setfield(L, -2, "script");
    return 1;
}

// Поле таблиці-аргументу -> значення з переліку; немає поля — -1
int optEnum(lua_State* L, const char* field, const char* const* names) {
    const int t = lua_getfield(L, 1, field);
    int r = -1;
    if (t != LUA_TNIL)
        r = luaL_checkoption(L, -1, nullptr, names);
    lua_pop(L, 1);
    return r;
}

int wp_set(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    const int mode = optEnum(L, "mode", WP_MODES);
    const int fit = optEnum(L, "fit", WP_FITS);
    bool hasColor = false, hasImage = false, hasScript = false;
    lua_Integer color = 0;
    char image[256] = "", script[256] = "";
    if (lua_getfield(L, 1, "color") != LUA_TNIL) {
        hasColor = true;
        color = luaL_checkinteger(L, -1);
    }
    if (lua_getfield(L, 1, "image") != LUA_TNIL) {
        hasImage = true;
        snprintf(image, sizeof(image), "%s", luaL_checkstring(L, -1));
    }
    if (lua_getfield(L, 1, "script") != LUA_TNIL) {
        hasScript = true;
        snprintf(script, sizeof(script), "%s", luaL_checkstring(L, -1));
    }
    lua_pop(L, 3);
    {
        ui::Lock lock;
        if (hasColor)
            wp::setColor(uint32_t(color) & 0xFFFFFF);
        if (hasImage)
            wp::setImage(image); // і режим Image
        if (hasScript)
            wp::setScript(script); // і режим Lua
        if (fit >= 0)
            wp::setFit(wp::Fit(fit));
        if (mode >= 0)
            wp::setMode(wp::Mode(mode)); // останнім: явний режим сильніший за setImage/setScript
        wp::apply();
    }
    return 0;
}

void pushList(lua_State* L, const char* const* names) {
    lua_newtable(L);
    for (int i = 0; names[i]; i++) {
        lua_pushstring(L, names[i]);
        lua_rawseti(L, -2, i + 1);
    }
}
} // namespace

void openSystemUi(lua_State* L); // systemui.cpp

void openSettings(lua_State* L) {
    openBtaudio(L);
    openSystemUi(L);
    if (lua_getglobal(L, "statusbar") == LUA_TTABLE) {
        lua_pushcfunction(L, sb_widgets);
        lua_setfield(L, -2, "widgets");
        lua_pushcfunction(L, sb_set_mode);
        lua_setfield(L, -2, "set_mode");
    }
    lua_pop(L, 1);

    static const luaL_Reg fb[] = {
        {"volume", fb_volume}, {"set_volume", fb_set_volume}, {"vibro", fb_vibro}, {"set_vibro", fb_set_vibro}, {nullptr, nullptr},
    };
    luaL_newlib(L, fb);
    lua_setglobal(L, "feedback");

    static const luaL_Reg wpl[] = {{"get", wp_get}, {"set", wp_set}, {nullptr, nullptr}};
    luaL_newlib(L, wpl);
    pushList(L, WP_MODES);
    lua_setfield(L, -2, "modes");
    pushList(L, WP_FITS);
    lua_setfield(L, -2, "fits");
    pushList(L, wp::IMAGE_EXTS);
    lua_setfield(L, -2, "image_exts");
    lua_setglobal(L, "wallpaper");
}
} // namespace luart

#else

namespace luart {
void openSettings(lua_State* L) {
    openBtaudio(L);
}
} // namespace luart

#endif
