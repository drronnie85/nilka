#include "keyboard.h"

#include <ctype.h>
#include <lvgl.h>

#include <algorithm>
#include <atomic>
#include <utility>

#include <nilka.h>

#include "system/luadata.h"
#include "system/notify.h"
#include "system/users.h"

namespace fs = nilka::fs;

namespace ui {
namespace keyboard {

namespace {

constexpr const char* PREFS = "keyboard";
constexpr size_t MAX_ROWS = 4, MAX_ROW = 14, MAX_RING = 48;

struct Raw {
    std::string name, shortName, ring;
    std::vector<std::string> rows, keys, shift;
    std::vector<std::pair<std::string, std::string>> upper;
};

void strings(lua_State* L, const char* name, std::vector<std::string>& out) {
    if (lua_getfield(L, 1, name) == LUA_TTABLE)
        for (int i = 1; i <= int(MAX_ROWS); i++) {
            if (lua_geti(L, -1, i) == LUA_TSTRING)
                out.emplace_back(lua_tostring(L, -1));
            lua_pop(L, 1);
        }
    lua_pop(L, 1);
}

int extract(lua_State* L) {
    Raw& r = *static_cast<Raw*>(lua_touserdata(L, lua_upvalueindex(1)));
    lua_settop(L, 1);
    r.name = luadata::field(L, "name");
    r.shortName = luadata::field(L, "short");
    r.ring = luadata::field(L, "ring");
    strings(L, "rows", r.rows);
    strings(L, "keys", r.keys);
    strings(L, "shift", r.shift);
    if (lua_getfield(L, 1, "upper") == LUA_TTABLE) {
        lua_pushnil(L);
        while (lua_next(L, -2)) {
            if (lua_type(L, -2) == LUA_TSTRING && lua_type(L, -1) == LUA_TSTRING && r.upper.size() < 64)
                r.upper.emplace_back(lua_tostring(L, -2), lua_tostring(L, -1));
            lua_pop(L, 1);
        }
    }
    return 0;
}

// Велика літера: латиниця (з Latin-1 і Extended-A) і кирилиця; решта — без змін
uint32_t upperCode(uint32_t c) {
    if ((c >= 'a' && c <= 'z') || (c >= 0xE0 && c <= 0xFE && c != 0xF7) || (c >= 0x430 && c <= 0x44F))
        return c - 0x20;
    if (c >= 0x450 && c <= 0x45F)
        return c - 0x50;
    if (c == 0xFF)
        return 0x178;
    const bool oddLower = (c >= 0x100 && c <= 0x137 && c != 0x131) || (c >= 0x14A && c <= 0x177) ||
                          (c >= 0x460 && c <= 0x481) || (c >= 0x48A && c <= 0x4BF) || (c >= 0x4D0 && c <= 0x52F);
    const bool evenLower = (c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E) || (c >= 0x4C1 && c <= 0x4CE);
    if ((oddLower && (c & 1)) || (evenLower && !(c & 1)))
        return c - 1;
    return c;
}

std::string upper(const std::string& ch, const Raw& r) {
    for (const auto& u : r.upper)
        if (u.first == ch)
            return u.second;
    if (ch.size() == 1)
        return std::string(1, char(upperCode(uint8_t(ch[0]))));
    if (ch.size() != 2)
        return ch;
    const uint32_t c = upperCode(uint32_t(uint8_t(ch[0]) & 0x1F) << 6 | (uint8_t(ch[1]) & 0x3F));
    return {char(0xC0 | (c >> 6)), char(0x80 | (c & 0x3F))};
}

Chars upper(const Chars& v, const Raw& r) {
    Chars out;
    for (const std::string& ch : v)
        out.push_back(upper(ch, r));
    return out;
}

// Місця клавіш (HID) рядами, як у полях keys / shift, і що на них у розкладці US
constexpr uint8_t POS[4][13] = {
    {0x35, 0x1E, 0x1F, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x2D, 0x2E},
    {0x14, 0x1A, 0x08, 0x15, 0x17, 0x1C, 0x18, 0x0C, 0x12, 0x13, 0x2F, 0x30, 0x31},
    {0x04, 0x16, 0x07, 0x09, 0x0A, 0x0B, 0x0D, 0x0E, 0x0F, 0x33, 0x34},
    {0x1D, 0x1B, 0x06, 0x19, 0x05, 0x11, 0x10, 0x36, 0x37, 0x38},
};
constexpr const char* US[2][4] = {
    {"`1234567890-=", "qwertyuiop[]\\", "asdfghjkl;'", "zxcvbnm,./"},
    {"~!@#$%^&*()_+", "QWERTYUIOP{}|", "ASDFGHJKL:\"", "ZXCVBNM<>?"},
};

void physical(const Raw& r, Layout& l) {
    std::vector<std::string> phys[2];
    for (auto& p : phys)
        p.assign(0x65, "");
    for (size_t row = 0; row < 4; row++) {
        Chars base, sh;
        if (row < r.keys.size())
            base = split(r.keys[row]);
        else if (r.keys.empty() && row && row - 1 < r.rows.size()) // лише літери: знаки екранної сітки стоять інакше
            for (const std::string& ch : split(r.rows[row - 1])) {
                if (ch.size() == 1 && !isalpha(uint8_t(ch[0])))
                    break;
                base.push_back(ch);
            }
        if (row < r.shift.size())
            sh = split(r.shift[row]);
        for (size_t i = 0; US[0][row][i]; i++) {
            const uint8_t code = POS[row][i];
            const std::string us(1, US[0][row][i]), usShift(1, US[1][row][i]);
            const std::string b = i < base.size() ? base[i] : us;
            std::string s = i < sh.size() ? sh[i] : upper(b, r);
            if (i >= sh.size() && s == b && b == us)
                s = usShift;
            phys[0][code] = b;
            phys[1][code] = s;
        }
    }
    // Цифрова частина й пробіл — однакові всюди; ISO-клавіша біля лівого Shift — як зворотна риска
    static constexpr char PAD[] = "/*-+\0" "1234567890.";
    for (auto& p : phys) {
        for (size_t i = 0; i < sizeof(PAD) - 1; i++)
            if (PAD[i])
                p[0x54 + i] = std::string(1, PAD[i]);
        p[0x2C] = " ";
        p[0x64] = p[0x31];
    }
    for (int i = 0; i < 2; i++)
        l.phys[i] = KeyChars(phys[i]);
}

bool parse(const std::string& path, Layout& l) {
    Raw r;
    std::string err;
    if (!luadata::load(path, extract, &r, &err)) {
        nilka::os::log("[keyboard] %s: %s\n", path.c_str(), err.c_str());
        return false;
    }
    for (const std::string& s : r.rows) {
        Chars row = split(s);
        if (row.empty() || row.size() > MAX_ROW) {
            nilka::os::log("[keyboard] %s: a row must have 1..%d characters\n", path.c_str(), int(MAX_ROW));
            return false;
        }
        l.rows[1].push_back(upper(row, r));
        l.rows[0].push_back(std::move(row));
    }
    if (l.rows[0].empty()) {
        nilka::os::log("[keyboard] %s: no rows\n", path.c_str());
        return false;
    }
    l.ring[0] = split(r.ring);
    if (l.ring[0].empty())
        for (const Chars& row : l.rows[0])
            l.ring[0].insert(l.ring[0].end(), row.begin(), row.end());
    if (l.ring[0].size() > MAX_RING)
        l.ring[0].resize(MAX_RING);
    l.ring[1] = upper(l.ring[0], r);
    physical(r, l);
    l.name = r.name.empty() ? l.id : r.name;
    l.shortName = r.shortName.empty() ? l.id : r.shortName;
    return true;
}

std::vector<Layout> loadAll() {
    std::vector<std::string> roots;
    const std::string home = users::homeOf(users::sessionUid());
    if (!home.empty())
        roots.push_back(home + "/.local/share/keyboards");
    roots.push_back(std::string(fs::USR) + "/share/keyboards");
    roots.push_back("/rom/share/keyboards");
    std::vector<Layout> out;
    size_t builtin = 0;
    for (const std::string& root : roots) {
        std::vector<fs::Entry> es;
        if (!fs::list(root, es))
            continue;
        builtin = out.size();
        for (const fs::Entry& e : es) {
            if (e.dir || e.name.size() < 5 || e.name.compare(e.name.size() - 4, 4, ".lua") != 0)
                continue;
            Layout l;
            l.id = e.name.substr(0, e.name.size() - 4);
            const bool dup = std::any_of(out.begin(), out.end(), [&](const Layout& o) { return o.id == l.id; });
            if (!dup && parse(fs::join(root, e.name), l))
                out.push_back(std::move(l));
        }
    }
    std::rotate(out.begin(), out.begin() + builtin, out.end()); // en, uk — першими
    return out;
}

std::vector<std::string> disabled() {
    const std::string s = users::prefString(PREFS, "off");
    std::vector<std::string> v;
    for (size_t p = 0; p < s.size();) {
        const size_t e = std::min(s.find(',', p), s.size());
        v.push_back(s.substr(p, e - p));
        p = e + 1;
    }
    return v;
}

bool has(const std::vector<std::string>& v, const std::string& id) {
    return std::find(v.begin(), v.end(), id) != v.end();
}

// Фізична клавіатура: стан живе в таску LVGL, перечитування просить будь-який
std::vector<Layout> cache;
size_t cur = 0;
std::atomic<bool> stale{true};
bool caps = false;
bool switchArmed = false; // натиснуто Alt і Shift, більше нічого: відпустять — наступна розкладка

void ensure() {
    if (!stale.exchange(false))
        return;
    const std::string want = last();
    cache = active();
    for (Layout& l : cache) { // ряди й кільце — лише для екранної клавіатури
        for (int i = 0; i < 2; i++) {
            std::vector<Chars>().swap(l.rows[i]);
            Chars().swap(l.ring[i]);
        }
    }
    cache.shrink_to_fit();
    cur = 0;
    for (size_t i = 0; i < cache.size(); i++)
        if (cache[i].id == want)
            cur = i;
}

void next() {
    ensure();
    if (cache.size() < 2)
        return;
    cur = (cur + 1) % cache.size();
    setLast(cache[cur].id);
    notify(LV_SYMBOL_KEYBOARD " " + cache[cur].shortName, 900, NotifyKind::Silent);
}

} // namespace

KeyChars::KeyChars(const std::vector<std::string>& v) {
    at.reserve(v.size() + 1);
    size_t n = 0;
    for (const std::string& s : v)
        n += s.size();
    all.reserve(n);
    for (const std::string& s : v) {
        at.push_back(uint16_t(all.size()));
        all += s;
    }
    at.push_back(uint16_t(all.size()));
}

void reload() {
    stale = true;
}

void setCurrent(const std::string& id) {
    ensure();
    for (size_t i = 0; i < cache.size(); i++)
        if (cache[i].id == id)
            cur = i;
}

std::string current() {
    ensure();
    return cache.empty() ? "" : cache[cur].id;
}

bool onKey(const nilka::Event& e) {
    namespace kbd = nilka::kbd;
    const uint8_t c = e.kbd.code, m = e.kbd.mods;
    if (e.type == nilka::EventType::KbdUp) {
        if (switchArmed && c >= kbd::LCtrl) {
            switchArmed = false;
            next();
            return true;
        }
        return false;
    }
    if (e.type == nilka::EventType::KbdDown) {
        switchArmed = c >= kbd::LCtrl && (m & kbd::Alt) && (m & kbd::Shift) && !(m & (kbd::Ctrl | kbd::Gui));
        if (c == kbd::CapsLock) {
            caps = !caps;
            return true;
        }
    }
    if (c == kbd::Space && (m & kbd::Gui)) {
        if (e.type == nilka::EventType::KbdDown)
            next();
        return true;
    }
    return false;
}

std::string text(const nilka::Event& e) {
    namespace kbd = nilka::kbd;
    if ((e.type != nilka::EventType::KbdDown && e.type != nilka::EventType::KbdRepeat) || (e.kbd.mods & (kbd::Ctrl | kbd::Gui)))
        return "";
    ensure();
    if (cache.empty())
        return "";
    const Layout& l = cache[cur];
    const uint8_t c = e.kbd.code;
    if (c >= l.phys[0].size())
        return "";
    const std::string low = l.phys[0][c];
    bool shift = e.kbd.mods & kbd::Shift;
    if (caps && upper(low, Raw()) != low) // Caps Lock — лише літери
        shift = !shift;
    return shift ? l.phys[1][c] : low;
}

Chars split(const std::string& s) {
    Chars v;
    for (size_t i = 0; i < s.size();) {
        size_t n = 1;
        while (i + n < s.size() && (uint8_t(s[i + n]) & 0xC0) == 0x80)
            n++;
        v.push_back(s.substr(i, n));
        i += n;
    }
    return v;
}

std::vector<Info> list() {
    const std::vector<std::string> off = disabled();
    std::vector<Info> v;
    for (const Layout& l : loadAll())
        v.push_back({l.id, l.name, l.shortName, !has(off, l.id)});
    return v;
}

bool setEnabled(const std::string& id, bool on) {
    bool known = false, other = false;
    for (const Info& i : list()) {
        known = known || i.id == id;
        other = other || (i.enabled && i.id != id);
    }
    if (!known || (!on && !other))
        return false;
    std::string s;
    for (const std::string& d : disabled())
        if (d != id)
            s += (s.empty() ? "" : ",") + d;
    if (!on)
        s += (s.empty() ? "" : ",") + id;
    users::putPrefString(PREFS, "off", s);
    reload();
    return true;
}

bool find(const std::string& id, Layout& out) {
    for (Layout& l : loadAll())
        if (l.id == id) {
            out = std::move(l);
            return true;
        }
    return false;
}

std::vector<Layout> active() {
    const std::vector<std::string> off = disabled();
    std::vector<Layout> all = loadAll(), v;
    if (std::any_of(all.begin(), all.end(), [&off](const Layout& l) { return !has(off, l.id); })) // без копій: рядки — кілобайти
        for (Layout& l : all)
            if (!has(off, l.id))
                v.push_back(std::move(l));
    if (v.empty()) // вимкнено все, що лишилось (єдину ввімкнену видалили з пакетом)
        v = std::move(all);
    return v;
}

std::string last() {
    return users::prefString(PREFS, "last", "en");
}

void setLast(const std::string& id) {
    if (id != last())
        users::putPrefString(PREFS, "last", id);
}

} // namespace keyboard
} // namespace ui
