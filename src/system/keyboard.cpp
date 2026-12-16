#include "keyboard.h"

#include <algorithm>
#include <utility>

#include <nilka.h>

#include "system/luadata.h"
#include "system/users.h"

namespace fs = nilka::fs;

namespace ui {
namespace keyboard {

namespace {

constexpr const char* PREFS = "keyboard";
constexpr size_t MAX_ROWS = 4, MAX_ROW = 14, MAX_RING = 48;

struct Raw {
    std::string name, shortName, ring;
    std::vector<std::string> rows;
    std::vector<std::pair<std::string, std::string>> upper;
};

int extract(lua_State* L) {
    Raw& r = *static_cast<Raw*>(lua_touserdata(L, lua_upvalueindex(1)));
    lua_settop(L, 1);
    r.name = luadata::field(L, "name");
    r.shortName = luadata::field(L, "short");
    r.ring = luadata::field(L, "ring");
    if (lua_getfield(L, 1, "rows") == LUA_TTABLE)
        for (int i = 1; i <= int(MAX_ROWS); i++) {
            if (lua_geti(L, -1, i) == LUA_TSTRING)
                r.rows.emplace_back(lua_tostring(L, -1));
            lua_pop(L, 1);
        }
    lua_pop(L, 1);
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

} // namespace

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
    return true;
}

std::vector<Layout> active() {
    const std::vector<std::string> off = disabled();
    std::vector<Layout> all = loadAll(), v;
    for (const Layout& l : all)
        if (!has(off, l.id))
            v.push_back(l);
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
