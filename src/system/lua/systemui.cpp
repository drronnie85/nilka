// Lua: системні екрани ОС для Параметрів і застосунків на Lua (rom/apps) — лише плати з екраном.
//   ui.brightness() -> % (без керованої підсвітки — програмна);  ui.set_brightness(p [, save = true])
//   ui.rotation() -> 0..3;  ui.set_rotation(r)
//   ui.buffer_lines() -> зараз, після перезапуску;  ui.set_buffer_lines(20 | 30 | 40) -> bool (root; діє з перезапуску)
//   ui.language() -> "en" | "uk";  ui.languages() -> {{code, name, short}, ...}
//   ui.set_language(code) — змінити мову: екрани перекладаються на місці (AppManager::retranslate), скрипт працює далі
//   ui.theme() -> id активної теми;  ui.themes() -> {{id, name, light, preview, dir}, ...}
//   ui.set_theme(id [, arg...]) — кольори й шпалери теми; екрани перебудовуються, скрипт запускається знову з arg
//   ui.launch(path [, arg...]) — Lua-застосунок без консолі (як системні з /rom/apps)
//   ui.open(what [, arg]) -> bool — відкрити екран ОС поверх (не чекає):
//     "files" path, "folder_ro" path, "volume" path, "text" path, "usbdrive", "icon" user, "switch_user", "logout", "terminal",
//     "desktop" тека (від ~/desktop або повний шлях — як тека стола)
//   ui.can_open(what) -> bool (напр. "usbdrive" — є лише з TinyUSB MSC)
//   ui.user_icon(name) -> іконка користувача для пункту меню (символ або шлях картинки)
//   ui.inject(kind, ...) — подія вводу, як від заліза (root): "rotate" n | "key" name (натиснути й відпустити) |
//     "gesture" name [x y] (назви — як у controller: "tap", "from_top"...) | "kbd" code [mods] (USB HID, натиснути й відпустити) |
//     "touch" x y (палець на екрані; без координат — підняти)
//   ui.screen_text() -> написи на екрані, рядок "x y w h вибрано текст" на кожен (root)
//   ui.render_stats() -> frames, avg_ms, max_ms — рендер LVGL з попереднього виклику (і скидає)
#include "runtime.h"

#include <lua.hpp>
#include <nilka.h>

#if NILKA_HAS_DISPLAY

#include <string.h>

#include <memory>
#include <string>
#include <vector>

#ifdef _MSC_VER
#define NOINLINE __declspec(noinline)
#else
#define NOINLINE __attribute__((noinline))
#endif

#include "apps/filemanager/filemanager.h"
#include "apps/desktop/desktop.h"
#include "apps/login/login.h"
#include "apps/luarunner/luarunner.h"
#include "apps/terminal/terminalapp.h"
#include "apps/textviewer/textviewer.h"
#include "apps/usbdrive/usbdriveapp.h"
#include "system/memguard.h"
#include "system/appmanager.h"
#include "system/uiopen.h"
#include "system/i18n.h"
#include "system/screen.h"
#include "system/notify.h"
#include "system/perm.h"
#include "system/statusbar.h"
#include "system/theme.h"
#include "system/ui.h"

namespace luart {
namespace {

// Налаштування екрана спільні (prefs "display") — пише root; змінювати їх з екрана може будь-хто (як і раніше)
struct AsRoot {
    int prev = nilka::os::uid();
    AsRoot() {
        nilka::os::setUid(0);
    }
    ~AsRoot() {
        nilka::os::setUid(prev);
    }
};

int u_brightness(lua_State* L) {
    if (!ui::brightnessSupported())
        lua_pushnil(L);
    else
        lua_pushinteger(L, ui::brightness());
    return 1;
}

int u_set_brightness(lua_State* L) {
    const int p = int(luaL_checkinteger(L, 1));
    const bool save = lua_isnone(L, 2) || lua_toboolean(L, 2);
    AsRoot r;
    ui::setBrightness(p, save);
    return 0;
}

int u_spin_gestures(lua_State* L) {
    lua_pushboolean(L, ui::spinGestures());
    return 1;
}

int u_set_spin_gestures(lua_State* L) {
    ui::setSpinGestures(lua_toboolean(L, 1));
    return 0;
}

int u_buffer_lines(lua_State* L) {
    const ui::BufferLines b = ui::bufferLines();
    lua_pushinteger(L, b.now);
    lua_pushinteger(L, b.saved);
    return 2;
}

int u_set_buffer_lines(lua_State* L) {
    lua_pushboolean(L, ui::setBufferLines(int(luaL_checkinteger(L, 1))));
    return 1;
}

int u_rotation(lua_State* L) {
    lua_pushinteger(L, ui::rotation());
    return 1;
}

int u_set_rotation(lua_State* L) {
    const int r = int(luaL_checkinteger(L, 1)) & 3;
    ui::post([r] { // перекладка екранів — у LVGL-таску (він root)
        ui::setRotation(r);
    });
    return 0;
}

const char* code(ui::Lang l) {
    return l == ui::Lang::Uk ? "uk" : "en";
}

int u_language(lua_State* L) {
    lua_pushstring(L, code(ui::language()));
    return 1;
}

int u_languages(lua_State* L) {
    lua_newtable(L);
    int i = 0;
    for (ui::Lang l : {ui::Lang::En, ui::Lang::Uk}) {
        lua_createtable(L, 0, 3);
        lua_pushstring(L, code(l));
        lua_setfield(L, -2, "code");
        lua_pushstring(L, ui::languageName(l));
        lua_setfield(L, -2, "name");
        lua_pushstring(L, ui::languageShort(l));
        lua_setfield(L, -2, "short");
        lua_rawseti(L, -2, ++i);
    }
    return 1;
}

std::vector<std::string>* argsFrom(lua_State* L, int first) {
    auto* v = new std::vector<std::string>();
    for (int i = first; i <= lua_gettop(L); i++)
        if (const char* s = lua_tostring(L, i))
            v->push_back(s);
    return v;
}

int u_set_language(lua_State* L) {
    const char* c = luaL_checkstring(L, 1);
    const ui::Lang l = strcmp(c, "uk") == 0 ? ui::Lang::Uk : ui::Lang::En;
    if (l == ui::language())
        return 0;
    ui::setLanguage(l); // особисте налаштування сеансу
    ui::post([] { ui::AppManager::retranslate(); });
    return 0;
}

int u_theme(lua_State* L) {
    lua_pushstring(L, ui::theme::current().c_str());
    return 1;
}

// ui.colors() -> {text, text_dim, primary, surface, surface2} — кольори теми, числа 0xRRGGBB
int u_colors(lua_State* L) {
    const std::pair<const char*, lv_color_t> c[] = {
        {"text", ui::theme::text()}, {"text_dim", ui::theme::textDim()}, {"primary", lv_theme_get_color_primary(nullptr)},
        {"surface", ui::theme::surface()}, {"surface2", ui::theme::surface2()}};
    lua_createtable(L, 0, 5);
    for (const auto& kv : c) {
        lua_pushinteger(L, lua_Integer(lv_color_to_u32(kv.second) & 0xFFFFFF));
        lua_setfield(L, -2, kv.first);
    }
    return 1;
}

void pushThemes(lua_State* L, const std::vector<ui::theme::Info>& ts) {
    lua_createtable(L, int(ts.size()), 0);
    int n = 0;
    for (const ui::theme::Info& t : ts) {
        lua_createtable(L, 0, 5);
        lua_pushstring(L, t.id.c_str());
        lua_setfield(L, -2, "id");
        lua_pushstring(L, t.name.c_str());
        lua_setfield(L, -2, "name");
        lua_pushboolean(L, t.light);
        lua_setfield(L, -2, "light");
        lua_pushstring(L, t.preview.c_str());
        lua_setfield(L, -2, "preview");
        lua_pushstring(L, t.dir.c_str());
        lua_setfield(L, -2, "dir");
        lua_rawseti(L, -2, ++n);
    }
}

int u_themes(lua_State* L) {
    pushThemes(L, ui::theme::list());
    return 1;
}

// C++-об'єкти — лише тут (не в кадрі функції, що кидає luaL_error: longjmp у MSVC розкручує їх)
#ifdef _MSC_VER
__declspec(noinline)
#else
__attribute__((noinline))
#endif
bool themeExists(const char* id) {
    for (const ui::theme::Info& t : ui::theme::list())
        if (t.id == id)
            return true;
    return false;
}

int u_set_theme(lua_State* L) {
    const char* id = luaL_checkstring(L, 1);
    if (!themeExists(id))
        return luaL_error(L, "ui.set_theme: no theme '%s'", id);
    std::vector<std::string>* args = argsFrom(L, 2);
    // Заново — лише застосунок з екрана: команда з оболонки міняла б тему й запускала себе без кінця
    std::string* script = new std::string(context(L)->gui ? context(L)->script : "");
    std::string* tid = new std::string(id);
    ui::post([script, args, tid] {
        std::string err;
        const lv_font_t* before = ui::theme::font(14);
        if (!ui::theme::set(*tid, &err)) // у LVGL-таску: тема LVGL — спільні стилі
            ui::notify(err, 2500, ui::NotifyKind::Error);
        delete tid;
        if (ui::theme::font(14) != before)
            ui::statusbar::reload(); // віджети намальовані старим шрифтом
        ui::AppManager::rebuild(DesktopApp::reopen(), !script->empty()); // показ — menu_wait (modules.cpp)
        if (!script->empty())
            LuaRunnerApp::relaunch(*script, *args);
        delete script;
        delete args;
    });
    return 0;
}

// Відкривати щось на екрані — лише скрипт із правом на екран (nilka.screen) або root. Інакше користувач з telnet
// запускав би свої скрипти на екрані від імені того, хто сидить за пристроєм (і його sudo / пароль root у діалозі)
void needScreenOrRoot(lua_State* L, const char* fn) {
    const Context* ctx = context(L);
    if (!(ctx && (ctx->screen || ctx->widget)) && nilka::os::uid() != 0) // віджет робочого столу: nilka.tap()
        luaL_error(L, "%s: only for apps started from the screen", fn);
}

// Новий застосунок має власну мітку (LuaRun::task). Системні екрани (/rom/apps) застосунок відкриває лише без аргументів
#ifdef _MSC_VER
__declspec(noinline)
#else
__attribute__((noinline))
#endif
bool launchFrom(lua_State* L) {
    const std::string path = nilka::fs::canonical(resolveOnly(L, lua_tostring(L, 1)));
    std::unique_ptr<std::vector<std::string>> args(argsFrom(L, 2));
    if (perm::restricted() && perm::idOf(path).empty() && (path.compare(0, 10, "/rom/apps/") != 0 || !args->empty()))
        return false;
    LuaRunnerApp::launch(path, *args);
    return true;
}

int u_launch(lua_State* L) {
    needScreenOrRoot(L, "ui.launch");
    luaL_checkstring(L, 1);
    if (!launchFrom(L))
        return luaL_error(L, "ui.launch: permission denied");
    return 0;
}

// ui.run_alone(cmd, title, ok_text, ...) — команда оболонки, коли цей скрипт завершиться, і знову він з аргументами ... Лише від
// root (ui.require_admin). Далі скрипт має одразу вийти: os.exit()
int u_run_alone(lua_State* L) {
    needScreenOrRoot(L, "ui.run_alone");
    const char* cmd = luaL_checkstring(L, 1);
    const char* title = luaL_checkstring(L, 2);
    const char* ok = luaL_checkstring(L, 3);
    if (nilka::os::uid() != 0 || !context(L)->gui)
        return luaL_error(L, "ui.run_alone: permission denied");
    std::vector<std::string>* args = argsFrom(L, 4);
    LuaRunnerApp::runAlone(cmd, title, ok, context(L)->script, *args);
    delete args;
    return 0;
}

bool canOpen(const std::string& what) {
    if (what == "usbdrive")
        return nilka::usbdrive::available();
    static const char* const ALL[] = {"files", "folder_ro", "volume", "text", "icon", "switch_user", "logout", "terminal", "desktop"};
    for (const char* a : ALL)
        if (what == a)
            return true;
    return false;
}

void openNow(const std::string& what, const std::string& arg) {
    if (!memguard::enough(memguard::Kind::Screen, what)) { // інакше std::bad_alloc посеред побудови екрана — перезапуск
        ui::notify(ui::tr("Out of memory"));
        return;
    }
    if (what == "files") { // без шляху (ярлик «Файли» на столі) — корінь
        if (arg.empty() || !FileManagerApp::openPath(arg))
            ui::AppManager::open(new FileManagerApp());
    }
    else if (what == "folder_ro")
        FileManagerApp::openReadOnly(arg);
    else if (what == "volume")
        FileManagerApp::openVolume(arg);
    else if (what == "text")
        ui::AppManager::open(new TextViewerApp(arg));
    else if (what == "usbdrive")
        ui::AppManager::open(new UsbDriveApp());
    else if (what == "icon")
        ui::AppManager::open(login::makeIconPicker(arg, nullptr));
    else if (what == "terminal")
        ui::AppManager::open(new TerminalApp(arg));
    else if (what == "switch_user")
        login::changeUser();
    else if (what == "logout")
        login::logout();
    else if (what == "desktop") // тека як стіл: "Games" (від ~/desktop) або повний шлях ("/rom/share/settings")
        ui::AppManager::open(new DesktopApp(arg));
}

int u_open(lua_State* L) {
    needScreenOrRoot(L, "ui.open");
    const char* what = luaL_checkstring(L, 1);
    const char* arg = luaL_optstring(L, 2, "");
    bool ok;
    {
        const std::string w = what, a = arg;
        ok = canOpen(w);
        // Переглядач читає файл у таску LVGL (root) — право читати перевіряємо тут, з uid скрипта
        if (ok && w == "text" && !nilka::fs::writable(a, "r"))
            ok = false;
        if (w == "terminal" && !a.empty() && perm::restricted()) // оболонка користувача дозволів застосунку не знає
            ok = false;
        if (ok) {
            ui::post([w, a] {
                openNow(w, a);
            });
        }
    }
    lua_pushboolean(L, ok);
    return 1;
}

int u_can_open(lua_State* L) {
    bool ok;
    {
        const std::string w = luaL_checkstring(L, 1);
        ok = canOpen(w);
    }
    lua_pushboolean(L, ok);
    return 1;
}

int u_user_icon(lua_State* L) {
    {
        const std::string n = luaL_checkstring(L, 1);
        const std::string i = login::iconOf(n);
        lua_pushstring(L, i.c_str());
    }
    return 1;
}

const char* const KEY_NAMES[] = {"up", "down", "left", "right", "a", "b", "c", "d", "select", "start"};
const char* const GESTURE_NAMES[] = {"tap", "long_press", "swipe_up", "swipe_down", "swipe_left", "swipe_right",
                                     "from_top", "from_bottom", "from_left", "from_right", "to_top", "to_bottom",
                                     "to_left", "to_right", "top_to_bottom", "bottom_to_top", "left_to_right",
                                     "right_to_left"};

int u_inject(lua_State* L) {
    const char* kind = luaL_checkstring(L, 1);
    nilka::Event e = {};
    if (!strcmp(kind, "rotate")) {
        e.type = nilka::EventType::Rotate;
        e.delta = int16_t(luaL_checkinteger(L, 2));
        nilka::input.inject(e);
        return 0;
    }
    if (!strcmp(kind, "key")) {
        const char* name = luaL_checkstring(L, 2);
        for (int k = 0; k < int(nilka::Key::Count); k++)
            if (!strcmp(name, KEY_NAMES[k])) {
                e.key = nilka::Key(k);
                e.type = nilka::EventType::KeyDown;
                nilka::input.inject(e);
                e.type = nilka::EventType::KeyUp;
                nilka::input.inject(e);
                return 0;
            }
        return luaL_error(L, "unknown key: %s", name);
    }
    if (!strcmp(kind, "gesture")) {
        const char* name = luaL_checkstring(L, 2);
        for (int g = 0; g <= int(nilka::Gesture::RightToLeft); g++)
            if (!strcmp(name, GESTURE_NAMES[g])) {
                e.type = nilka::EventType::Gesture;
                e.gesture = nilka::Gesture(g);
                e.pt.x = int16_t(luaL_optinteger(L, 3, ui::screen().w / 2));
                e.pt.y = int16_t(luaL_optinteger(L, 4, ui::screen().h / 2));
                nilka::input.inject(e);
                return 0;
            }
        return luaL_error(L, "unknown gesture: %s", name);
    }
    if (!strcmp(kind, "kbd")) {
        const uint8_t code = uint8_t(luaL_checkinteger(L, 2)), mods = uint8_t(luaL_optinteger(L, 3, 0));
        nilka::kbd::report(mods, &code, 1);
        nilka::kbd::report(0, nullptr, 0);
        return 0;
    }
    if (!strcmp(kind, "touch")) { // x, y — палець на екрані; без них — підняти
        nilka::input.injectTouch(int16_t(luaL_optinteger(L, 2, 0)), int16_t(luaL_optinteger(L, 3, 0)), !lua_isnoneornil(L, 2));
        return 0;
    }
    return luaL_error(L, "unknown event kind: %s", kind);
}

NOINLINE void pushScreenText(lua_State* L) { // std::string — не в кадрі, крізь який може йти помилка Lua
    std::string s = ui::screenText();
    pushOwned(L, s);
}

int u_screen_text(lua_State* L) {
    pushScreenText(L);
    return 1;
}

int u_render_stats(lua_State* L) {
    const ui::RenderStats s = ui::takeRenderStats();
    lua_pushinteger(L, lua_Integer(s.frames));
    lua_pushnumber(L, s.frames ? lua_Number(s.totalMs) / s.frames : 0);
    lua_pushinteger(L, lua_Integer(s.maxMs));
    return 3;
}

} // namespace

void openSystemUi(lua_State* L) {
    static const luaL_Reg fns[] = {
        {"brightness", u_brightness}, {"set_brightness", u_set_brightness}, {"rotation", u_rotation},
        {"buffer_lines", u_buffer_lines}, {"set_buffer_lines", u_set_buffer_lines},
        {"spin_gestures", u_spin_gestures}, {"set_spin_gestures", u_set_spin_gestures},
        {"set_rotation", u_set_rotation}, {"language", u_language}, {"languages", u_languages},
        {"set_language", u_set_language}, {"theme", u_theme}, {"colors", u_colors}, {"themes", u_themes}, {"set_theme", u_set_theme}, {"launch", u_launch}, {"run_alone", u_run_alone}, {"open", u_open},
        {"can_open", u_can_open}, {"user_icon", u_user_icon}, {"inject", u_inject}, {"screen_text", u_screen_text},
        {"render_stats", u_render_stats}, {nullptr, nullptr},
    };
    if (lua_getglobal(L, "ui") == LUA_TTABLE) {
        luaL_setfuncs(L, fns, 0);
        uiFrames(L);
    }
    lua_pop(L, 1);
}

} // namespace luart


namespace uiopen {

bool available(const std::string& name) {
    return luart::canOpen(name);
}

void open(const std::string& name, const std::string& arg) {
    if (luart::canOpen(name))
        luart::openNow(name, arg);
}

const char* title(const std::string& name) {
    static const char* const T[][2] = {{"files", "Files"}, {"terminal", "Terminal"}, {"usbdrive", "USB drive"},
                                       {"switch_user", "Log in as..."}, {"logout", "Log out"}, {"folder_ro", "Files"},
                                       {"volume", "Files"}, {"text", "Text"}, {"icon", "Icon"}, {"desktop", "Desktop"}};
    for (const auto& t : T)
        if (name == t[0])
            return t[1];
    return "";
}

const char* icon(const std::string& name) {
    if (name == "terminal")
        return LV_SYMBOL_KEYBOARD;
    if (name == "usbdrive")
        return LV_SYMBOL_USB;
    if (name == "switch_user")
        return LV_SYMBOL_LOOP;
    if (name == "logout")
        return LV_SYMBOL_POWER;
    if (name == "text")
        return LV_SYMBOL_FILE;
    if (name == "icon")
        return LV_SYMBOL_IMAGE;
    if (name == "volume")
        return LV_SYMBOL_DRIVE;
    return LV_SYMBOL_DIRECTORY;
}

} // namespace uiopen

#endif
