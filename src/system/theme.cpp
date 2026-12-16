#include "theme.h"

#include <algorithm>
#include <cstring>

#include <lua.hpp>
#include <nilka.h>

#include "system/i18n.h"
#include "system/themefont.h"
#include "system/ui.h"
#include "system/users.h"
#include "system/wallpaper.h"

namespace fs = nilka::fs;

namespace ui {
namespace theme {

namespace {

constexpr const char* DEFAULT_ID = "dark";

constexpr int FONT_SIZES[] = {14, 20, 28, 48};
const lv_font_t* const STOCK[] = {&lv_font_montserrat_14, &lv_font_montserrat_20, &lv_font_montserrat_28, &lv_font_montserrat_48};

struct Palette {
    uint32_t primary, secondary, text, textDim, surface, surface2;
    uint32_t move, moveText; // пункт меню під час перенесення
};
constexpr uint32_t AUTO = 0xFFFFFFFF; // чорний або білий — за яскравістю підкладки
constexpr Palette DARK = {0x2E9BFF, 0xFF9F2E, 0xFFFFFF, 0xB0B0B0, 0x1E2228, 0x2A2F36, 0xFF9F2E, AUTO};
constexpr Palette LIGHT = {0x2E9BFF, 0xFF9F2E, 0x15191E, 0x4A525C, 0xF2F4F7, 0xDCE1E7, 0xFF9F2E, AUTO};

// Опис теми з theme.lua
struct Theme {
    std::string nameEn, nameUk;
    bool light = false;
    Palette pal = DARK;
    bool highlight = true;
    bool hasWallpaper = false;
    std::string wpFile, wpScript, wpFit;
    bool wpColor = false;
    uint32_t wpRgb = 0;
    std::string preview;
    std::string fonts[4];
    std::vector<std::pair<std::string, SoundSpec>> sounds;
};

std::string curId = DEFAULT_ID;
std::vector<std::pair<std::string, SoundSpec>> curSounds; // під soundMtx: читає таск, що грає звук
nilka::os::RecursiveMutex* soundMtx = nullptr;
Palette pal = DARK;
bool isLight = false;
bool hasHighlight = true;
const lv_font_t* curFonts[4] = {STOCK[0], STOCK[1], STOCK[2], STOCK[3]};

bool exists(const std::string& p) {
    fs::Entry e;
    return fs::stat(p, e);
}

void* luaAlloc(void*, void* p, size_t, size_t n) {
    if (n == 0) {
        free(p);
        return nullptr;
    }
    return nilka::os::reallocLarge(p, n);
}

void stepLimit(lua_State* L, lua_Debug*) {
    luaL_error(L, "theme.lua: too long");
}

bool readText(const std::string& path, std::string& out) {
    FILE* f = fs::open(path, "rb");
    if (!f)
        return false;
    char buf[512];
    size_t n;
    out.clear();
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0 && out.size() < 16384)
        out.append(buf, n);
    fs::close(f);
    return true;
}

// Поле таблиці на вершині стеку
std::string strField(lua_State* L, const char* k) {
    lua_getfield(L, -1, k);
    std::string s = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "";
    lua_pop(L, 1);
    return s;
}

bool colorField(lua_State* L, const char* k, uint32_t& out) {
    lua_getfield(L, -1, k);
    const bool ok = lua_isinteger(L, -1);
    if (ok)
        out = uint32_t(lua_tointeger(L, -1)) & 0xFFFFFF;
    lua_pop(L, 1);
    return ok;
}

// Без функцій у значеннях — лише літерали: виконуємо фрагмент у порожньому оточенні
int extract(lua_State* L) {
    Theme& t = *static_cast<Theme*>(lua_touserdata(L, lua_upvalueindex(1)));
    luaL_checktype(L, 1, LUA_TTABLE);
    lua_settop(L, 1);
    lua_getfield(L, 1, "name");
    if (lua_type(L, -1) == LUA_TSTRING) {
        t.nameEn = t.nameUk = lua_tostring(L, -1);
    } else if (lua_istable(L, -1)) {
        t.nameEn = strField(L, "en");
        t.nameUk = strField(L, "uk");
        if (t.nameUk.empty())
            t.nameUk = t.nameEn;
    }
    lua_pop(L, 1);
    t.light = strField(L, "base") == "light";
    t.pal = t.light ? LIGHT : DARK;
    t.preview = strField(L, "preview");
    if (lua_getfield(L, 1, "highlight") == LUA_TBOOLEAN)
        t.highlight = lua_toboolean(L, -1);
    lua_pop(L, 1);
    if (lua_getfield(L, 1, "colors") == LUA_TTABLE) {
        colorField(L, "primary", t.pal.primary);
        if (colorField(L, "secondary", t.pal.secondary))
            t.pal.move = t.pal.secondary; // типово
        colorField(L, "move", t.pal.move);
        colorField(L, "move_text", t.pal.moveText);
        colorField(L, "text", t.pal.text);
        colorField(L, "text_dim", t.pal.textDim);
        colorField(L, "surface", t.pal.surface);
        colorField(L, "surface2", t.pal.surface2);
    }
    lua_pop(L, 1);
    if (lua_getfield(L, 1, "fonts") == LUA_TTABLE)
        for (int i = 0; i < 4; i++) {
            if (lua_geti(L, -1, FONT_SIZES[i]) == LUA_TSTRING)
                t.fonts[i] = lua_tostring(L, -1);
            lua_pop(L, 1);
        }
    lua_pop(L, 1);
    if (lua_getfield(L, 1, "sounds") == LUA_TTABLE) {
        lua_pushnil(L);
        while (lua_next(L, -2)) {
            if (lua_type(L, -2) == LUA_TSTRING && t.sounds.size() < 16) {
                SoundSpec s;
                if (lua_type(L, -1) == LUA_TSTRING) {
                    s.rtttl = lua_tostring(L, -1);
                } else if (lua_istable(L, -1)) {
                    s.file = strField(L, "file");
                    s.rtttl = strField(L, "rtttl");
                    s.wave = strField(L, "wave");
                }
                if (!s.file.empty() || !s.rtttl.empty())
                    t.sounds.emplace_back(lua_tostring(L, -2), s);
            }
            lua_pop(L, 1);
        }
    }
    lua_pop(L, 1);
    if (lua_getfield(L, 1, "wallpaper") == LUA_TTABLE) {
        t.hasWallpaper = true;
        t.wpFile = strField(L, "file");
        t.wpScript = strField(L, "script");
        t.wpFit = strField(L, "fit");
        t.wpColor = colorField(L, "color", t.wpRgb);
    }
    lua_pop(L, 1);
    return 0;
}

bool parse(const std::string& dir, Theme& t, std::string* err) {
    std::string code;
    if (!readText(fs::join(dir, "theme.lua"), code)) {
        if (err)
            *err = "no theme.lua in " + dir;
        return false;
    }
    lua_State* L = lua_newstate(luaAlloc, nullptr);
    if (!L)
        return false;
    luaL_requiref(L, "_G", luaopen_base, 1); // потрібна лише для lua_pcall; оточення фрагмента — порожнє
    lua_settop(L, 0);
    lua_sethook(L, stepLimit, LUA_MASKCOUNT, 100000);
    bool ok = false;
    if (luaL_loadbufferx(L, code.data(), code.size(), "=theme.lua", "t") == LUA_OK) {
        lua_newtable(L);
        lua_setupvalue(L, -2, 1); // _ENV = {}
        if (lua_pcall(L, 0, 1, 0) == LUA_OK) {
            if (lua_istable(L, -1)) {
                lua_pushlightuserdata(L, &t);
                lua_pushcclosure(L, extract, 1);
                lua_insert(L, -2);
                ok = lua_pcall(L, 1, 0, 0) == LUA_OK;
            } else {
                lua_pushstring(L, "theme.lua must return a table");
            }
        }
    }
    if (!ok && err)
        *err = lua_isstring(L, -1) ? lua_tostring(L, -1) : "theme.lua: error";
    lua_close(L);
    if (ok && t.nameEn.empty())
        t.nameEn = t.nameUk = fs::basename(dir);
    if (ok && t.preview.empty() && exists(fs::join(dir, "preview.png")))
        t.preview = "preview.png";
    for (auto& s : t.sounds)
        if (!s.second.file.empty() && s.second.file.find("..") == std::string::npos)
            s.second.file = fs::join(dir, s.second.file);
        else
            s.second.file.clear();
    return ok;
}

std::vector<std::string> roots() {
    std::vector<std::string> r;
    const std::string home = users::homeOf(users::sessionUid());
    if (!home.empty())
        r.push_back(home + "/.local/share/themes");
    r.push_back(std::string(fs::USR) + "/share/themes");
    r.push_back("/rom/share/themes");
    return r;
}

std::string findDir(const std::string& id) {
    if (id.empty() || id.find('/') != std::string::npos || id == "." || id == "..")
        return "";
    for (const std::string& r : roots()) {
        const std::string d = fs::join(r, id);
        if (exists(fs::join(d, "theme.lua")))
            return d;
    }
    return "";
}

void setSounds(std::vector<std::pair<std::string, SoundSpec>>&& s) {
    if (!soundMtx)
        soundMtx = new nilka::os::RecursiveMutex();
    soundMtx->lock();
    curSounds = std::move(s);
    soundMtx->unlock();
}

void apply(const Palette& p, bool light, bool highlight, const std::string* fonts = nullptr, const std::string& dir = "") {
    for (int i = 0; i < 4; i++) {
        const lv_font_t* f = nullptr;
        if (fonts && !fonts[i].empty() && fonts[i].find("..") == std::string::npos)
            f = loadFont(fs::join(dir, fonts[i]), STOCK[i]);
        curFonts[i] = f ? f : STOCK[i];
    }
    pal = p;
    isLight = light;
    hasHighlight = highlight;
    lv_display_t* d = display();
    if (!d)
        return;
    lv_display_set_theme(d, lv_theme_default_init(d, lv_color_hex(p.primary), lv_color_hex(p.secondary), !light,
                                                  font(20)));
}

int fitIndex(const std::string& s) {
    static const char* const FITS[] = {"center", "tile", "stretch", "fit", "fill"};
    for (int i = 0; i < 5; i++)
        if (s == FITS[i])
            return i;
    return -1;
}

} // namespace

std::vector<Info> list() {
    std::vector<Info> out;
    const bool uk = language() == Lang::Uk;
    for (const std::string& r : roots()) {
        std::vector<fs::Entry> es;
        if (!fs::list(r, es))
            continue;
        for (const fs::Entry& e : es) {
            if (!e.dir)
                continue;
            bool dup = false;
            for (const Info& i : out)
                dup = dup || i.id == e.name;
            if (dup)
                continue;
            const std::string dir = fs::join(r, e.name);
            Theme t;
            if (!parse(dir, t, nullptr))
                continue;
            Info i;
            i.id = e.name;
            i.dir = dir;
            i.name = uk ? t.nameUk : t.nameEn;
            i.light = t.light;
            i.preview = t.preview.empty() ? "" : fs::join(dir, t.preview);
            out.push_back(i);
        }
    }
    // Вбудовані (Темна, Світла) — першими, решта — як знайшлись
    std::stable_partition(out.begin(), out.end(), [](const Info& i) { return i.dir.rfind("/rom/", 0) == 0; });
    return out;
}

std::string current() {
    return curId;
}

bool light() {
    return isLight;
}

bool highlight() {
    return hasHighlight;
}

lv_color_t move() {
    return lv_color_hex(pal.move);
}

lv_color_t moveText() {
    if (pal.moveText != AUTO)
        return lv_color_hex(pal.moveText);
    return lv_color_luminance(move()) > 160 ? lv_color_black() : lv_color_white();
}

void load() {
    curId = users::prefString("ui", "theme", DEFAULT_ID);
    Theme t;
    const std::string dir = findDir(curId);
    if (dir.empty() || !parse(dir, t, nullptr)) {
        if (!dir.empty() || curId != DEFAULT_ID)
            nilka::os::log("[theme] '%s' not found, using built-in dark\n", curId.c_str());
        apply(DARK, false, true);
        setSounds({});
        return;
    }
    apply(t.pal, t.light, t.highlight, t.fonts, dir);
    setSounds(std::move(t.sounds));
}

bool sound(const std::string& event, SoundSpec& out) {
    if (!soundMtx)
        return false;
    soundMtx->lock();
    bool found = false;
    for (const auto& s : curSounds)
        if (s.first == event) {
            out = s.second;
            found = true;
            break;
        }
    soundMtx->unlock();
    return found;
}

bool set(const std::string& id, std::string* err) {
    const std::string dir = findDir(id);
    Theme t;
    if (dir.empty()) {
        if (err)
            *err = "no theme '" + id + "'";
        return false;
    }
    if (!parse(dir, t, err))
        return false;
    curId = id;
    users::putPrefString("ui", "theme", id);
    apply(t.pal, t.light, t.highlight, t.fonts, dir);
    setSounds(std::move(t.sounds));
    // Тема замінює шпалери: свої (картинка / Lua / колір) або без шпалер
    namespace wp = wallpaper;
    if (!t.hasWallpaper) {
        wp::setMode(wp::Mode::None);
    } else if (!t.wpScript.empty()) {
        wp::setScript(fs::join(dir, t.wpScript));
    } else if (!t.wpFile.empty()) {
        if (t.wpColor)
            wp::setColor(t.wpRgb);
        wp::setImage(fs::join(dir, t.wpFile));
        const int f = fitIndex(t.wpFit);
        if (f >= 0)
            wp::setFit(wp::Fit(f));
    } else if (t.wpColor) {
        wp::setColor(t.wpRgb);
        wp::setMode(wp::Mode::Color);
    } else {
        wp::setMode(wp::Mode::None);
    }
    wp::apply();
    return true;
}

const lv_font_t* font(int size) {
    for (int i = 0; i < 3; i++)
        if (size <= FONT_SIZES[i])
            return curFonts[i];
    return curFonts[3];
}

lv_color_t text() {
    return lv_color_hex(pal.text);
}

lv_color_t textDim() {
    return lv_color_hex(pal.textDim);
}

lv_color_t surface() {
    return lv_color_hex(pal.surface);
}

lv_color_t surface2() {
    return lv_color_hex(pal.surface2);
}

} // namespace theme
} // namespace ui
