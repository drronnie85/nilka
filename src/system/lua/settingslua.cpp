// Особисті налаштування екрана для системних Lua-застосунків (rom/apps): статусбар, звук відгуку, шпалери.
// Значення — у ~/.config/nilka/<base>.conf користувача сеансу: писати може root або сам користувач сеансу.
//   statusbar.widgets() / layout() / set_layout{left, center, right} / reload();  ui.frames()
//   feedback.volume() / set_volume(0..100), feedback.vibro() / set_vibro(bool)
//   wallpaper.get() -> {mode, fit, color, image, script}; wallpaper.set{...} — змінені поля й перемалювати;
//   screensaver.get() -> {file ("" — немає), minutes, off, screen, inhibited (хто не дає гасити)}; .inhibit(bool); screensaver.set{file, minutes, off}; .screen_off(); .wake([seconds]); screensaver.show() -> bool;
//   wallpaper.modes / fits / image_exts — списки значень
// І BT-колонка (є й без екрана): btaudio.available (поле), status(), devices(), scan(), connect(addr [, name]),
//   connect_last(), disconnect(), forget() (останні чотири — root)
// Bluetooth-клавіатура (BLE, є й без мосту): btkeyboard.available, enabled(), status(), devices();
//   set_enabled(bool) (діє після перезапуску), scan(), connect(addr), forget() — root
// BLE-спостерігач (той самий стек, що й клавіатура): ble.available, running(), enabled(), set_enabled(bool) (root, з
//   перезапуском), observe(seconds) (0 — стоп), observing(), adverts([within_s]) -> {{addr, random, rssi, age, since,
//   count, adv, rsp}} (age/since — мс від останнього/першого пакета; adv/rsp — сирі AD-структури), clear()
//   advertise(payloads, interval_s) (root; payloads — список рядків байтів, порожній/nil — стоп), advertising() — передавач
//   для перевірки детектора спаму (крутить випадкову адресу; на другому пристрої)
// BLE-клавіатура для комп'ютера (nilka як HID-пристрій, лише з екраном — розкладки): blekeyboard.available, start([name]),
//   stop(), status() -> {state, peer, passkey, num, caps, scroll, revision}, forget(), type(text [, layout]) -> typed, missed,
//   key(spec | code [, layout | mods]), send(mods, {codes}), media(name | usage [, hold]).
// USB-клавіатура (nilka::usbkbd): usbkeyboard.available, start() (COM-порт зникає до перезапуску), stop() (перезапуск),
//   status() -> {state, num, caps, scroll, revision}; type/key/send/media — ті самі
#include "runtime.h"

#include <lua.hpp>
#include <nilka.h>

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <string>
#include <vector>

namespace luart {
namespace {
namespace bt = nilka::btaudio;
namespace bk = nilka::blekbd;
namespace bl = nilka::ble;

// btaudio.available — поле (через __index: міст може озватися вже після старту скрипта); supported — плата з мостом
int bt_index(lua_State* L) {
    const char* k = luaL_checkstring(L, 2);
    if (strcmp(k, "available") == 0)
        lua_pushboolean(L, bt::available());
    else if (strcmp(k, "supported") == 0)
        lua_pushboolean(L, bt::supported());
    else if (strcmp(k, "enabled") == 0)
        lua_pushboolean(L, bt::enabled());
    else
        return 0;
    return 1;
}

int bt_set_enabled(lua_State* L) {
    bt::setEnabled(lua_toboolean(L, 1));
    return 0;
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

template <class D>
void pushDevices(lua_State* L, const std::vector<D>& ds) {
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

int bk_enabled(lua_State* L) {
    lua_pushboolean(L, bk::enabled());
    return 1;
}

int bk_set_enabled(lua_State* L) {
    bk::setEnabled(lua_toboolean(L, 1));
    return 0;
}

// {state, addr, name, battery, passkey ("012345" — набрати на клавіатурі), error, revision}
int bk_status(lua_State* L) {
    char addr[24], name[72], err[40];
    int battery, passkey;
    uint32_t revision;
    const char* state;
    {
        const bk::Status s = bk::status();
        snprintf(addr, sizeof(addr), "%s", s.addr.c_str());
        snprintf(name, sizeof(name), "%s", s.name.c_str());
        snprintf(err, sizeof(err), "%s", s.error.c_str());
        battery = s.battery;
        passkey = s.passkey;
        revision = s.revision;
        state = bk::stateName(s.state);
    }
    lua_createtable(L, 0, 7);
    lua_pushstring(L, state);
    lua_setfield(L, -2, "state");
    lua_pushstring(L, addr);
    lua_setfield(L, -2, "addr");
    lua_pushstring(L, name);
    lua_setfield(L, -2, "name");
    if (battery >= 0) {
        lua_pushinteger(L, battery);
        lua_setfield(L, -2, "battery");
    }
    if (passkey >= 0) {
        char b[12];
        snprintf(b, sizeof(b), "%06d", passkey);
        lua_pushstring(L, b);
        lua_setfield(L, -2, "passkey");
    }
    if (*err) {
        lua_pushstring(L, err);
        lua_setfield(L, -2, "error");
    }
    lua_pushinteger(L, lua_Integer(revision));
    lua_setfield(L, -2, "revision");
    return 1;
}

int bk_devices(lua_State* L) {
    auto* ds = new std::vector<bk::Device>(bk::devices());
    pushDevices(L, *ds);
    delete ds;
    return 1;
}

int bk_scan(lua_State* L) {
    lua_pushboolean(L, bk::scan());
    return 1;
}

int bk_connect(lua_State* L) {
    const char* addr = luaL_checkstring(L, 1);
    lua_pushboolean(L, bk::connect(addr));
    return 1;
}

int bk_forget(lua_State* L) {
    lua_pushboolean(L, bk::forget());
    return 1;
}

void openBtkeyboard(lua_State* L) {
    static const luaL_Reg fns[] = {
        {"enabled", bk_enabled}, {"set_enabled", bk_set_enabled}, {"status", bk_status}, {"devices", bk_devices},
        {"scan", bk_scan}, {"connect", bk_connect}, {"forget", bk_forget}, {nullptr, nullptr},
    };
    luaL_newlib(L, fns);
    lua_pushboolean(L, bk::available());
    lua_setfield(L, -2, "available");
    lua_setglobal(L, "btkeyboard");
}

int ble_running(lua_State* L) {
    lua_pushboolean(L, bl::running());
    return 1;
}

int ble_observe(lua_State* L) {
    const lua_Number s = luaL_checknumber(L, 1);
    lua_pushboolean(L, bl::observe(s <= 0 ? 0 : uint32_t(s * 1000)));
    return 1;
}

int ble_observing(lua_State* L) {
    lua_pushboolean(L, bl::observing());
    return 1;
}

int ble_adverts(lua_State* L) {
    const lua_Number within = luaL_optnumber(L, 1, 0);
    auto* v = new std::vector<bl::Advert>(bl::adverts(within <= 0 ? 0 : uint32_t(within * 1000))); // як bt_devices
    const uint32_t now = nilka::os::millis();
    lua_createtable(L, int(v->size()), 0);
    for (size_t i = 0; i < v->size(); i++) {
        const bl::Advert& a = (*v)[i];
        lua_createtable(L, 0, 8);
        lua_pushstring(L, a.addr.c_str());
        lua_setfield(L, -2, "addr");
        lua_pushboolean(L, a.random);
        lua_setfield(L, -2, "random");
        lua_pushinteger(L, a.rssi);
        lua_setfield(L, -2, "rssi");
        lua_pushinteger(L, lua_Integer(now - a.last));
        lua_setfield(L, -2, "age");
        lua_pushinteger(L, lua_Integer(now - a.first));
        lua_setfield(L, -2, "since");
        lua_pushinteger(L, lua_Integer(a.count));
        lua_setfield(L, -2, "count");
        lua_pushlstring(L, a.adv.data(), a.adv.size());
        lua_setfield(L, -2, "adv");
        lua_pushlstring(L, a.rsp.data(), a.rsp.size());
        lua_setfield(L, -2, "rsp");
        lua_rawseti(L, -2, lua_Integer(i + 1));
    }
    delete v;
    return 1;
}

int ble_clear(lua_State*) {
    bl::clear();
    return 0;
}

// ble.advertise(payloads, interval_s) — передавач для перевірки детектора спаму; payloads — список рядків байтів
// (сирі AD-дані), порожній або nil — стоп
int ble_advertise(lua_State* L) {
    std::vector<std::string> ads;
    if (lua_istable(L, 1)) {
        const int n = int(lua_rawlen(L, 1));
        for (int i = 1; i <= n; i++) {
            lua_rawgeti(L, 1, i);
            size_t len = 0;
            const char* p = lua_tolstring(L, -1, &len);
            if (p && len)
                ads.emplace_back(p, len);
            lua_pop(L, 1);
        }
    }
    const lua_Number s = luaL_optnumber(L, 2, 0.1);
    lua_pushboolean(L, bl::advertise(ads, s <= 0 ? 100 : uint32_t(s * 1000)));
    return 1;
}

int ble_advertising(lua_State* L) {
    lua_pushboolean(L, bl::advertising());
    return 1;
}

void openBle(lua_State* L) {
    static const luaL_Reg fns[] = {
        {"running", ble_running}, {"enabled", bk_enabled}, {"set_enabled", bk_set_enabled}, {"observe", ble_observe},
        {"observing", ble_observing}, {"adverts", ble_adverts}, {"clear", ble_clear},
        {"advertise", ble_advertise}, {"advertising", ble_advertising}, {nullptr, nullptr},
    };
    luaL_newlib(L, fns);
    lua_pushboolean(L, bl::available());
    lua_setfield(L, -2, "available");
    lua_setglobal(L, "ble");
}

void openBtaudio(lua_State* L) {
    static const luaL_Reg fns[] = {
        {"status", bt_status},       {"devices", bt_devices},       {"set_enabled", bt_set_enabled},
        {"scan", bt_scan},           {"connect", bt_connect},         {"connect_last", bt_connect_last},
        {"disconnect", bt_disconnect}, {"forget", bt_forget},         {nullptr, nullptr},
    };
    luaL_newlib(L, fns);
    lua_createtable(L, 0, 1);
    lua_pushcfunction(L, bt_index);
    lua_setfield(L, -2, "__index");
    lua_setmetatable(L, -2);
    lua_setglobal(L, "btaudio");
}
} // namespace
} // namespace luart

#if NILKA_HAS_DISPLAY
#include "system/feedback.h"
#include "system/imagecodec.h"
#include "system/statusbar.h"
#include "system/ui.h"
#include "system/keepawake.h"
#include "system/keyboard.h"
#include "apps/desktop/deskwidgets.h"
#include "system/screensaver.h"
#include "system/wallpaper.h"

namespace luart {
namespace {
namespace sb = ui::statusbar;
namespace wp = ui::wallpaper;

#ifdef _MSC_VER
#define NOINLINE __declspec(noinline)
#else
#define NOINLINE __attribute__((noinline))
#endif

// --- blekeyboard / usbkeyboard: nilka як клавіатура для комп'ютера (nilka::ble::hid / nilka::usbkbd). Друк, назви
// клавіш і мультимедійні — спільні, звіти йдуть через Transport (upvalue функцій). Помилки Lua — лише поза кадрами з
// об'єктами C++ (MSVC розкручує longjmp через них), тож робота — в NOINLINE-функціях
namespace hd = nilka::ble::hid;
namespace uk = nilka::usbkbd;

struct Transport {
    bool (*keys)(uint8_t, const uint8_t*, size_t);
    bool (*consumer)(uint16_t);
    uint8_t (*leds)();
};
const Transport BLE_KBD = {hd::keys, hd::consumer, [] { return hd::status().leds; }};
const Transport USB_KBD = {uk::keys, uk::consumer, [] { return uk::status().leds; }};

const Transport* transport(lua_State* L) {
    return static_cast<const Transport*>(lua_touserdata(L, lua_upvalueindex(1)));
}

NOINLINE void pushHidStatus(lua_State* L) {
    const hd::Status s = hd::status();
    lua_createtable(L, 0, 7);
    lua_pushstring(L, hd::stateName(s.state));
    lua_setfield(L, -2, "state");
    lua_pushstring(L, s.peer.c_str());
    lua_setfield(L, -2, "peer");
    if (s.passkey >= 0) {
        char b[8];
        snprintf(b, sizeof(b), "%06d", s.passkey);
        lua_pushstring(L, b);
        lua_setfield(L, -2, "passkey");
    }
    lua_pushboolean(L, (s.leds & 1) != 0);
    lua_setfield(L, -2, "num");
    lua_pushboolean(L, (s.leds & 2) != 0);
    lua_setfield(L, -2, "caps");
    lua_pushboolean(L, (s.leds & 4) != 0);
    lua_setfield(L, -2, "scroll");
    lua_pushinteger(L, lua_Integer(s.revision));
    lua_setfield(L, -2, "revision");
}

int bh_status(lua_State* L) {
    pushHidStatus(L);
    return 1;
}

NOINLINE bool hidStart(const char* name) {
    return hd::start(name ? name : "");
}

int bh_start(lua_State* L) {
    const char* name = luaL_optstring(L, 1, nullptr);
    lua_pushboolean(L, hidStart(name));
    return 1;
}

int bh_stop(lua_State*) {
    hd::stop();
    return 0;
}

int bh_forget(lua_State* L) {
    lua_pushboolean(L, hd::forget());
    return 1;
}

// Символ -> клавіша й Shift за розкладкою (яка ввімкнена на комп'ютері)
struct Typer {
    std::vector<std::pair<std::string, uint16_t>> map; // символ -> код | 0x100 (Shift)

    bool load(const std::string& id) {
        ui::keyboard::Layout l;
        if (!ui::keyboard::find(id, l))
            return false;
        // Спершу основне поле (без Shift, з ним), тоді цифрова частина — її цифри залежать від Num Lock
        for (int pass = 0; pass < 2; pass++)
            for (int shift = 0; shift < 2; shift++)
                for (size_t code = 0; code < l.phys[shift].size(); code++) {
                    const std::string ch = l.phys[shift][code];
                    if (ch.empty() || (code >= 0x54 && code <= 0x63) != (pass == 1) || find(ch))
                        continue;
                    map.push_back({ch, uint16_t(code | (shift ? 0x100 : 0))});
                }
        map.push_back({"\n", 0x28});
        map.push_back({"\t", 0x2B});
        return true;
    }
    const uint16_t* find(const std::string& ch) const {
        for (const auto& p : map)
            if (p.first == ch)
                return &p.second;
        return nullptr;
    }
};

constexpr uint8_t SHIFT_BIT = 0x02, CAPS_LOCK = 0x39;

// Натиснути й відпустити; false — не підключено
bool click(const Transport* t, uint8_t mods, uint8_t code) {
    if (!t->keys(mods, &code, code ? 1 : 0))
        return false;
    nilka::os::sleepMs(8);
    const bool ok = t->keys(0, nullptr, 0);
    nilka::os::sleepMs(8);
    return ok;
}

// Розкладка "alt": символи кодами Alt+цифри (Windows) — байдуже, яка мова ввімкнена на комп'ютері. Лише друковні ASCII:
// код понад 127 Windows розуміє за мовою вводу. \n і \t — звичайні клавіші
NOINLINE int typeAlt(const Transport* tr, const char* text, int* missed) {
    constexpr uint8_t ALT_BIT = 0x04, NUM_LOCK = 0x53, KP_1 = 0x59, KP_0 = 0x62;
    const bool num = (tr->leds() & 1) != 0; // без Num Lock цифрова частина — стрілки
    if (!num && !click(tr, 0, NUM_LOCK))
        return 0;
    const auto report = [tr](uint8_t mods, uint8_t code) {
        const bool ok = tr->keys(mods, &code, code ? 1 : 0);
        nilka::os::sleepMs(8);
        return ok;
    };
    int typed = 0;
    *missed = 0;
    for (const std::string& ch : ui::keyboard::split(text)) {
        if (ch == "\r")
            continue;
        if (ch == "\n" || ch == "\t") {
            if (!click(tr, 0, ch == "\n" ? 0x28 : 0x2B))
                break;
            typed++;
            continue;
        }
        if (ch.size() != 1 || ch[0] < 0x20 || ch[0] > 0x7E) {
            (*missed)++;
            continue;
        }
        char code[4];
        snprintf(code, sizeof(code), "%d", ch[0]);
        bool ok = report(ALT_BIT, 0);
        for (const char* d = code; ok && *d; d++)
            ok = report(ALT_BIT, *d == '0' ? KP_0 : uint8_t(KP_1 + *d - '1')) && report(ALT_BIT, 0);
        if (!report(0, 0) || !ok) // Alt відпустити і після збою
            break;
        typed++;
    }
    if (!num)
        click(tr, 0, NUM_LOCK); // повернути, як було
    return typed;
}

// -1 — немає розкладки; інакше надруковано, у missed — символи, яких у розкладці немає
NOINLINE int typeText(const Transport* tr, const char* text, const char* layout, int* missed) {
    Typer t;
    if (!t.load(layout))
        return -1;
    const bool caps = (tr->leds() & 2) != 0; // Caps Lock на комп'ютері перевернув би літери
    if (caps && !click(tr, 0, CAPS_LOCK))
        return 0;
    int typed = 0;
    *missed = 0;
    for (const std::string& ch : ui::keyboard::split(text)) {
        if (ch == "\r") // \r\n — один Enter
            continue;
        const uint16_t* k = t.find(ch);
        if (!k) {
            (*missed)++;
            continue;
        }
        if (!click(tr, *k & 0x100 ? SHIFT_BIT : 0, uint8_t(*k)))
            break;
        typed++;
    }
    if (caps)
        click(tr, 0, CAPS_LOCK);
    return typed;
}

int bh_type(lua_State* L) {
    const char* text = luaL_checkstring(L, 1);
    const char* layout = luaL_optstring(L, 2, "en");
    int missed = 0;
    const int typed = strcmp(layout, "alt") == 0 ? typeAlt(transport(L), text, &missed)
                                                 : typeText(transport(L), text, layout, &missed);
    if (typed < 0)
        return luaL_error(L, "no keyboard layout '%s'", layout);
    lua_pushinteger(L, typed);
    lua_pushinteger(L, missed);
    return 2;
}

struct Named {
    const char* name;
    uint16_t code;
};

const Named MODS[] = {
    {"ctrl", 0x01}, {"control", 0x01}, {"shift", 0x02}, {"alt", 0x04}, {"option", 0x04}, {"gui", 0x08}, {"win", 0x08},
    {"cmd", 0x08}, {"super", 0x08}, {"meta", 0x08}, {"rctrl", 0x10}, {"rshift", 0x20}, {"ralt", 0x40}, {"altgr", 0x40},
    {"rgui", 0x80},
};

const Named KEYS[] = {
    {"enter", 0x28}, {"return", 0x28}, {"esc", 0x29}, {"escape", 0x29}, {"backspace", 0x2A}, {"tab", 0x2B},
    {"space", 0x2C}, {"capslock", 0x39}, {"printscreen", 0x46}, {"scrolllock", 0x47}, {"pause", 0x48},
    {"insert", 0x49}, {"home", 0x4A}, {"pageup", 0x4B}, {"delete", 0x4C}, {"del", 0x4C}, {"end", 0x4D},
    {"pagedown", 0x4E}, {"right", 0x4F}, {"left", 0x50}, {"down", 0x51}, {"up", 0x52}, {"numlock", 0x53},
    {"menu", 0x65}, {"plus", 0x2E | 0x100}, {"minus", 0x2D},
};

const Named MEDIA[] = {
    {"play", 0xCD}, {"pause", 0xCD}, {"play_pause", 0xCD}, {"next", 0xB5}, {"prev", 0xB6}, {"previous", 0xB6},
    {"stop", 0xB7}, {"mute", 0xE2}, {"volume_up", 0xE9}, {"volume_down", 0xEA}, {"brightness_up", 0x6F},
    {"brightness_down", 0x70}, {"home", 0x223}, {"back", 0x224}, {"search", 0x221}, {"calculator", 0x192},
    {"mail", 0x18A}, {"browser", 0x196}, {"eject", 0xB8},
};

template <size_t N>
int lookup(const Named (&t)[N], const std::string& s) {
    for (const Named& n : t)
        if (s == n.name)
            return n.code;
    return -1;
}

std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z')
            c = char(c - 'A' + 'a');
    return s;
}

// "ctrl+shift+t", "enter", "f5", "ctrl++", "alt+ї" -> модифікатори й код; false — невідома назва (у bad)
NOINLINE bool parseKey(const char* spec, const char* layout, uint8_t* mods, uint8_t* code, char* bad, size_t badSize) {
    std::string s = spec, key;
    if (s.size() >= 2 && s.compare(s.size() - 2, 2, "++") == 0) {
        key = "+";
        s.resize(s.size() - 2);
    } else {
        const size_t p = s.rfind('+');
        key = p == std::string::npos ? s : s.substr(p + 1);
        s = p == std::string::npos ? "" : s.substr(0, p);
    }
    *mods = 0;
    for (size_t p = 0; p < s.size();) {
        const size_t e = std::min(s.find('+', p), s.size());
        const int m = lookup(MODS, lower(s.substr(p, e - p)));
        if (m < 0) {
            snprintf(bad, badSize, "%s", s.substr(p, e - p).c_str());
            return false;
        }
        *mods |= uint8_t(m);
        p = e + 1;
    }
    const std::string k = lower(key);
    int c = lookup(KEYS, k);
    if (c < 0 && k.size() >= 2 && k.size() <= 3 && k[0] == 'f' && isdigit(uint8_t(k[1]))) {
        const int n = atoi(k.c_str() + 1);
        if (n >= 1 && n <= 12)
            c = 0x3A + n - 1;
        else if (n >= 13 && n <= 24)
            c = 0x68 + n - 13;
    }
    if (c < 0) { // символ — за розкладкою (велика латинська з Shift; "ctrl+C" — те саме, що "ctrl+shift+c")
        Typer t;
        const uint16_t* f = t.load(layout) ? t.find(key) : nullptr;
        if (f)
            c = *f;
    }
    if (c < 0 || key.empty()) {
        snprintf(bad, badSize, "%s", key.c_str());
        return false;
    }
    if (c & 0x100)
        *mods |= SHIFT_BIT;
    *code = uint8_t(c);
    return true;
}

// key(spec | code [, layout]) — натиснути й відпустити
int bh_key(lua_State* L) {
    uint8_t mods = 0, code = 0;
    if (lua_type(L, 1) == LUA_TNUMBER) {
        code = uint8_t(luaL_checkinteger(L, 1));
        mods = uint8_t(luaL_optinteger(L, 2, 0));
    } else {
        const char* spec = luaL_checkstring(L, 1);
        const char* layout = luaL_optstring(L, 2, "en");
        char bad[48];
        if (!parseKey(spec, layout, &mods, &code, bad, sizeof(bad)))
            return luaL_error(L, "unknown key '%s'", bad);
    }
    lua_pushboolean(L, click(transport(L), mods, code));
    return 1;
}

// send(mods, {codes}) — звіт як є: що натиснуто, тримається до наступного; send() — усе відпустити
int bh_send(lua_State* L) {
    const uint8_t mods = uint8_t(luaL_optinteger(L, 1, 0));
    uint8_t codes[6];
    size_t n = 0;
    if (lua_istable(L, 2))
        for (lua_Integer i = 1; i <= lua_Integer(lua_rawlen(L, 2)) && n < 6; i++) {
            lua_rawgeti(L, 2, i);
            codes[n++] = uint8_t(lua_tointeger(L, -1));
            lua_pop(L, 1);
        }
    lua_pushboolean(L, transport(L)->keys(mods, codes, n));
    return 1;
}

NOINLINE int mediaCode(const char* name) {
    return lookup(MEDIA, lower(name));
}

// media(name | usage [, hold]) — мультимедійна клавіша: натиснути й відпустити; hold = true — лише натиснути,
// false — відпустити
int bh_media(lua_State* L) {
    int usage;
    if (lua_type(L, 1) == LUA_TNUMBER) {
        usage = int(luaL_checkinteger(L, 1));
    } else {
        const char* name = luaL_checkstring(L, 1);
        usage = mediaCode(name);
        if (usage < 0)
            return luaL_error(L, "unknown media key '%s'", name);
    }
    const Transport* t = transport(L);
    bool ok;
    if (lua_isnoneornil(L, 2)) {
        ok = t->consumer(uint16_t(usage));
        nilka::os::sleepMs(8);
        ok = t->consumer(0) && ok;
    } else {
        ok = t->consumer(lua_toboolean(L, 2) ? uint16_t(usage) : 0);
    }
    lua_pushboolean(L, ok);
    return 1;
}

int uk_start(lua_State* L) {
    lua_pushboolean(L, uk::start());
    return 1;
}

int uk_stop(lua_State*) {
    uk::stop();
    return 0;
}

int uk_status(lua_State* L) {
    const uk::Status s = uk::status();
    lua_createtable(L, 0, 5);
    lua_pushstring(L, uk::stateName(s.state));
    lua_setfield(L, -2, "state");
    lua_pushboolean(L, (s.leds & 1) != 0);
    lua_setfield(L, -2, "num");
    lua_pushboolean(L, (s.leds & 2) != 0);
    lua_setfield(L, -2, "caps");
    lua_pushboolean(L, (s.leds & 4) != 0);
    lua_setfield(L, -2, "scroll");
    lua_pushinteger(L, lua_Integer(s.revision));
    lua_setfield(L, -2, "revision");
    return 1;
}

// Таблиця з власними start/stop/status і спільними type/key/send/media поверх транспорту
void openKeyboard(lua_State* L, const char* global, const Transport* t, const luaL_Reg* own, bool available) {
    static const luaL_Reg shared[] = {
        {"type", bh_type}, {"key", bh_key}, {"send", bh_send}, {"media", bh_media}, {nullptr, nullptr},
    };
    lua_newtable(L);
    luaL_setfuncs(L, own, 0);
    lua_pushlightuserdata(L, const_cast<Transport*>(t));
    luaL_setfuncs(L, shared, 1);
    lua_pushboolean(L, available);
    lua_setfield(L, -2, "available");
    lua_setglobal(L, global);
}

void openHidKeyboards(lua_State* L) {
    static const luaL_Reg ble[] = {
        {"start", bh_start}, {"stop", bh_stop}, {"status", bh_status}, {"forget", bh_forget}, {nullptr, nullptr},
    };
    openKeyboard(L, "blekeyboard", &BLE_KBD, ble, nilka::ble::available());
    static const luaL_Reg usb[] = {
        {"start", uk_start}, {"stop", uk_stop}, {"status", uk_status}, {nullptr, nullptr},
    };
    openKeyboard(L, "usbkeyboard", &USB_KBD, usb, uk::available());
}

// statusbar.widgets() -> {{id, path, name, icon, desc}, ...} — доступні віджети (за назвою)
NOINLINE void pushWidgets(lua_State* L, const char* kind) {
    const std::vector<WidgetInfo> ws = listWidgets(kind);
    lua_createtable(L, int(ws.size()), 0);
    for (size_t i = 0; i < ws.size(); i++) {
        lua_createtable(L, 0, 5);
        const std::pair<const char*, const std::string*> f[] = {
            {"id", &ws[i].id}, {"path", &ws[i].path}, {"name", &ws[i].name}, {"icon", &ws[i].icon}, {"desc", &ws[i].desc}};
        for (const auto& kv : f) {
            lua_pushlstring(L, kv.second->data(), kv.second->size());
            lua_setfield(L, -2, kv.first);
        }
        lua_rawseti(L, -2, lua_Integer(i + 1));
    }
}

int sb_widgets(lua_State* L) {
    pushWidgets(L, APPLETS);
    return 1;
}

// desktop.widgets() — так само, віджети робочого столу (на столі віджет — ярлик на його файл: desktop.add/has/remove, pkglua.cpp)
int dw_widgets(lua_State* L) {
    pushWidgets(L, deskwidgets::KIND);
    return 1;
}

// statusbar.layout() -> {left = {id...}, center = {...}, right = {...}} (особисте; чого немає — вимкнено)
NOINLINE void pushLayout(lua_State* L) {
    const sb::Layout l = sb::layout();
    lua_createtable(L, 0, 3);
    const std::pair<const char*, const std::vector<std::string>*> g[] = {{"left", &l.left}, {"center", &l.center}, {"right", &l.right}};
    for (const auto& kv : g) {
        lua_createtable(L, int(kv.second->size()), 0);
        for (size_t i = 0; i < kv.second->size(); i++) {
            lua_pushlstring(L, (*kv.second)[i].data(), (*kv.second)[i].size());
            lua_rawseti(L, -2, lua_Integer(i + 1));
        }
        lua_setfield(L, -2, kv.first);
    }
}

int sb_layout(lua_State* L) {
    pushLayout(L);
    return 1;
}

NOINLINE void addId(std::vector<std::string>* v, const char* s) {
    v->push_back(s);
}

NOINLINE void saveLayout(sb::Layout* l) {
    sb::setLayout(*l);
}

// statusbar.set_layout{left = {...}, center = {...}, right = {...}} — одразу наживо
int sb_set_layout(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    sb::Layout* l = new sb::Layout();
    const char* names[] = {"left", "center", "right"};
    std::vector<std::string>* g[] = {&l->left, &l->center, &l->right};
    for (int k = 0; k < 3; k++) {
        if (lua_getfield(L, 1, names[k]) == LUA_TTABLE) {
            const lua_Integer n = lua_rawlen(L, -1);
            for (lua_Integer i = 1; i <= n; i++) {
                lua_rawgeti(L, -1, i);
                if (lua_type(L, -1) == LUA_TSTRING)
                    addId(g[k], lua_tostring(L, -1));
                lua_pop(L, 1);
            }
        }
        lua_pop(L, 1);
    }
    saveLayout(l);
    delete l;
    return 0;
}

// statusbar.reload() — перезапустити всі віджети
int sb_reload(lua_State*) {
    sb::reload();
    return 0;
}

// ui.frames() -> кадрів LVGL, кадрів напряму (pushFrame) — лічильники з початку роботи (для FPS)
int ui_frames(lua_State* L) {
    uint32_t a = 0, b = 0;
    ui::frameCounters(a, b);
    lua_pushinteger(L, lua_Integer(a));
    lua_pushinteger(L, lua_Integer(b));
    return 2;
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

// Середня яскравість центральної зони картинки (0..255, BT.601) — там меню й текст: чи пасує до теми; -1 — не вдалося.
// Зона — середні 60 % по ширині й висоті (на круглому екрані безпечна зона — ~70 % кола)
#ifdef _MSC_VER
__declspec(noinline)
#else
__attribute__((noinline))
#endif
int imageLuma(const char* path) {
    struct Acc : ui::image::Sink {
        uint64_t sum = 0, n = 0;
        int x0 = 0, x1 = 0, y0 = 0, y1 = 0;
        bool begin(int w, int h) override {
            x0 = w / 5;
            x1 = w - w / 5;
            y0 = h / 5;
            y1 = h - h / 5;
            return w > 0 && h > 0;
        }
        void block(int bx, int by, int w, int h, const uint8_t* rgba) override {
            for (int yy = 0; yy < h; yy++) {
                const int y = by + yy;
                if (y < y0 || y >= y1)
                    continue;
                for (int xx = (yy % 3); xx < w; xx += 3) { // кожен третій піксель — досить
                    const int x = bx + xx;
                    if (x < x0 || x >= x1)
                        continue;
                    const uint8_t* p = rgba + (yy * w + xx) * 4;
                    const uint32_t a = p[3];
                    // прозоре — на чорному тлі (колір шпалер під ним невідомий)
                    sum += (uint32_t(p[0]) * 77 + uint32_t(p[1]) * 150 + uint32_t(p[2]) * 29) * a / 255 >> 8;
                    n++;
                }
            }
        }
    } acc;
    size_t n = 0;
    uint8_t* data = ui::image::readFile(path, n);
    if (!data)
        return -1;
    const std::string err = ui::image::decode(data, n, acc);
    nilka::os::reallocLarge(data, 0);
    return err.empty() && acc.n ? int(acc.sum / acc.n) : -1;
}

// wallpaper._luma(path) (службова: перевірка контрасту в застосунку шпалер) -> 0..255 | nil
int wp_luma(lua_State* L) {
    const int v = imageLuma(luaL_checkstring(L, 1));
    if (v < 0)
        lua_pushnil(L);
    else
        lua_pushinteger(L, v);
    return 1;
}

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

NOINLINE void pushInhibited(lua_State* L) {
    std::string who;
    {
        ui::Lock lock;
        who = ui::screensaver::inhibitedBy();
    }
    if (who.empty())
        return;
    lua_pushstring(L, who.c_str());
    lua_setfield(L, -2, "inhibited");
}

int ss_get(lua_State* L) {
    lua_createtable(L, 0, 6);
    lua_pushboolean(L, ui::screensaver::wakeOnMotion());
    lua_setfield(L, -2, "motion");
    lua_pushstring(L, ui::screensaver::file().c_str());
    lua_setfield(L, -2, "file");
    lua_pushinteger(L, ui::screensaver::minutes());
    lua_setfield(L, -2, "minutes");
    lua_pushinteger(L, ui::screensaver::offMinutes());
    lua_setfield(L, -2, "off");
    lua_pushboolean(L, ui::screenPowered());
    lua_setfield(L, -2, "screen");
    pushInhibited(L);
    return 1;
}

// screensaver.inhibit(bool) — поки вікно скрипта верхнє: ні заставки, ні вимкнення екрана. Кінець скрипта знімає.
NOINLINE void setInhibit(Context* ctx, bool on) {
    ui::Lock lock;
    ctx->keepAwake->who = nilka::fs::basename(ctx->script);
    ctx->keepAwake->on = on;
}

int ss_inhibit(lua_State* L) {
    needScreen(L, "screensaver.inhibit");
    luaL_checktype(L, 1, LUA_TBOOLEAN);
    Context* ctx = context(L);
    if (!ctx->keepAwake) // сервіс, шпалери, віджет: свого вікна для цього не мають
        return luaL_error(L, "screensaver.inhibit: only for apps");
    setInhibit(ctx, lua_toboolean(L, 1));
    return 0;
}

int ss_set(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    const char* file = lua_getfield(L, 1, "file") == LUA_TNIL ? nullptr : luaL_checkstring(L, -1);
    const int min = lua_getfield(L, 1, "minutes") == LUA_TNIL ? 0 : int(luaL_checknumber(L, -1));
    const int off = lua_getfield(L, 1, "off") == LUA_TNIL ? -1 : int(luaL_checknumber(L, -1));
    const int motion = lua_getfield(L, 1, "motion") == LUA_TNIL ? -1 : lua_toboolean(L, -1);
    ui::Lock lock;
    if (motion >= 0)
        ui::screensaver::setWakeOnMotion(motion != 0);
    if (off >= 0)
        ui::screensaver::setOffMinutes(off);
    if (file)
        ui::screensaver::setFile(file);
    if (min > 0)
        ui::screensaver::setMinutes(min);
    return 0;
}

// screensaver.wake([seconds]) — екран спить або йде заставка — увімкнути на seconds і повернути, як було (тривога, будильник — і з
// сервісу); уже світить — нічого. Без seconds або торкнулись — далі звичайний відлік
int ss_wake(lua_State* L) {
    if (!context(L)->screen && nilka::os::uid() != 0)
        needScreen(L, "screensaver.wake");
    const lua_Number sec = luaL_optnumber(L, 1, 0);
    luaL_argcheck(L, sec >= 0 && sec <= 3600, 1, "0..3600 seconds");
    ui::Lock lock;
    ui::screensaver::interrupt(uint32_t(sec * 1000));
    return 0;
}

// Вимкнути екран зараз (увімкне дотик, кнопка чи новий застосунок)
int ss_off(lua_State* L) {
    needScreen(L, "screensaver.screen_off");
    ui::Lock lock;
    ui::screensaver::screenOff();
    return 0;
}

// screensaver.keep_on([bool]) -> bool — не гасити екран (швидка панель); без аргументу — як є
int ss_keep(lua_State* L) {
    needScreen(L, "screensaver.keep_on");
    ui::Lock lock;
    if (!lua_isnoneornil(L, 1))
        ui::screensaver::setKeepOn(lua_toboolean(L, 1));
    lua_pushboolean(L, ui::screensaver::keepOn());
    return 1;
}

// Показати зараз; false — файлу немає
int ss_show(lua_State* L) {
    needScreen(L, "screensaver.show");
    bool ok;
    {
        ui::Lock lock;
        ok = ui::screensaver::show();
    }
    lua_pushboolean(L, ok);
    return 1;
}

// keyboard.layouts() -> {{id, name, short, enabled}...}; keyboard.set_enabled(id, bool) -> bool (остання ввімкнена — false)
int kb_layouts(lua_State* L) {
    auto* v = new (lua_newuserdatauv(L, sizeof(std::vector<ui::keyboard::Info>), 0))
        std::vector<ui::keyboard::Info>(ui::keyboard::list());
    lua_createtable(L, int(v->size()), 0);
    for (size_t i = 0; i < v->size(); i++) {
        const ui::keyboard::Info& k = (*v)[i];
        lua_createtable(L, 0, 4);
        lua_pushstring(L, k.id.c_str());
        lua_setfield(L, -2, "id");
        lua_pushstring(L, k.name.c_str());
        lua_setfield(L, -2, "name");
        lua_pushstring(L, k.shortName.c_str());
        lua_setfield(L, -2, "short");
        lua_pushboolean(L, k.enabled);
        lua_setfield(L, -2, "enabled");
        lua_rawseti(L, -2, lua_Integer(i + 1));
    }
    v->~vector();
    return 1;
}

int kb_set_enabled(lua_State* L) {
    const char* id = luaL_checkstring(L, 1);
    lua_pushboolean(L, ui::keyboard::setEnabled(id, lua_toboolean(L, 2)));
    return 1;
}

void pushList(lua_State* L, const char* const* names) {
    lua_newtable(L);
    for (int i = 0; names[i]; i++) {
        lua_pushstring(L, names[i]);
        lua_rawseti(L, -2, i + 1);
    }
}
} // namespace

int keyboardRead(lua_State* L); // display.cpp: події клавіатури отримує полотно

static int kb_connected(lua_State* L) {
    lua_pushboolean(L, nilka::kbd::connected());
    return 1;
}

// Поля хоста віджетів — у таблиці на вершині стеку
void statusbarHost(lua_State* L) {
    static const luaL_Reg sbl[] = {
        {"widgets", sb_widgets}, {"layout", sb_layout}, {"set_layout", sb_set_layout}, {"reload", sb_reload}, {nullptr, nullptr},
    };
    luaL_setfuncs(L, sbl, 0);
}

void desktopHost(lua_State* L) {
    static const luaL_Reg dw[] = {{"widgets", dw_widgets}, {nullptr, nullptr}};
    luaL_setfuncs(L, dw, 0);
}

void uiFrames(lua_State* L) {
    lua_pushcfunction(L, ui_frames);
    lua_setfield(L, -2, "frames");
}

static void openFeedback(lua_State* L) {
    static const luaL_Reg fb[] = {
        {"volume", fb_volume}, {"set_volume", fb_set_volume}, {"vibro", fb_vibro}, {"set_vibro", fb_set_vibro}, {nullptr, nullptr},
    };
    luaL_newlib(L, fb);
    lua_setglobal(L, "feedback");
}

static void openScreensaver(lua_State* L) {
    static const luaL_Reg ssl[] = {{"get", ss_get}, {"set", ss_set}, {"show", ss_show}, {"screen_off", ss_off}, {"wake", ss_wake}, {"keep_on", ss_keep},
                                    {"inhibit", ss_inhibit}, {nullptr, nullptr}};
    luaL_newlib(L, ssl);
    lua_setglobal(L, "screensaver");
}

static void openKeyboardModule(lua_State* L) {
    static const luaL_Reg kbl[] = {{"layouts", kb_layouts}, {"set_enabled", kb_set_enabled}, {"read", keyboardRead},
                                    {"connected", kb_connected}, {nullptr, nullptr}};
    luaL_newlib(L, kbl);
    lua_setglobal(L, "keyboard");
}

static void openWallpaper(lua_State* L) {
    static const luaL_Reg wpl[] = {{"get", wp_get}, {"set", wp_set}, {"_luma", wp_luma}, {nullptr, nullptr}};
    luaL_newlib(L, wpl);
    pushList(L, WP_MODES);
    lua_setfield(L, -2, "modes");
    pushList(L, WP_FITS);
    lua_setfield(L, -2, "fits");
    pushList(L, wp::IMAGE_EXTS);
    lua_setfield(L, -2, "image_exts");
    lua_setglobal(L, "wallpaper");
}

extern const Module SETTINGS_MODULES[];
const Module SETTINGS_MODULES[] = {
    {"btaudio", openBtaudio},
    {"btkeyboard", openBtkeyboard},
    {"ble", openBle},
    {"blekeyboard", openHidKeyboards},
    {"usbkeyboard", openHidKeyboards},
    {"feedback", openFeedback},
    {"screensaver", openScreensaver},
    {"keyboard", openKeyboardModule},
    {"wallpaper", openWallpaper},
    {nullptr, nullptr},
};
} // namespace luart

#else

namespace luart {
extern const Module SETTINGS_MODULES[];
const Module SETTINGS_MODULES[] = {
    {"btaudio", openBtaudio},
    {"btkeyboard", openBtkeyboard},
    {"ble", openBle},
    {nullptr, nullptr},
};
} // namespace luart

#endif
