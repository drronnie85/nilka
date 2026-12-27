// Lua: pkg (пакетний менеджер) і desktop (ярлики робочого столу).
//   pkg.list() -> {{name, version, title, desc, main, app_dir}, ...}
//   pkg.info(name | "file.zip") -> таблиця | nil;  pkg.files(name) -> {"f /шлях", ...}
//   pkg.install("file.zip" [, force]) -> true | nil, err;  pkg.remove(name [, purge]) -> true | nil, err
//   pkg.compare(a, b) -> -1 | 0 | 1;  pkg.owner(path) -> name | nil;  pkg.data_dirs(name) -> {шлях...}
//   desktop.add(target [, args]) -> шлях ярлика | nil, err;  desktop.remove(target | ярлик) -> скільки прибрано
//   desktop.list() -> {{file, target, args}, ...};  desktop.has(target) -> bool
#include <algorithm>
#include <cstring>
#include <new>

#include <lua.hpp>
#include <nilka.h>

#include "runtime.h"
#include "system/pkg/pkg.h"
#if NILKA_HAS_DISPLAY
#include "system/statusbar.h"
#endif
#include "system/users.h"
#include "system/shell/shell.h"

namespace luart {

namespace {

namespace fs = nilka::fs;

// C++-об'єкт у userdata з __gc: живе, поки Lua не прибере (помилки Lua — longjmp, деструктори стеку не викликаються)
template <class T>
int boxGc(lua_State* L) {
    static_cast<T*>(lua_touserdata(L, 1))->~T();
    return 0;
}

template <class T>
T* box(lua_State* L) {
    void* p = lua_newuserdatauv(L, sizeof(T), 0);
    lua_createtable(L, 0, 1);
    lua_pushcfunction(L, boxGc<T>);
    lua_setfield(L, -2, "__gc");
    lua_setmetatable(L, -2);
    return new (p) T();
}

void setStr(lua_State* L, const char* k, const std::string& v) {
    lua_pushlstring(L, v.data(), v.size());
    lua_setfield(L, -2, k);
}

void pushList(lua_State* L, const std::vector<std::string>& v) {
    lua_createtable(L, int(v.size()), 0);
    for (size_t k = 0; k < v.size(); k++) {
        lua_pushlstring(L, v[k].data(), v[k].size());
        lua_rawseti(L, -2, lua_Integer(k + 1));
    }
}

void pushInfo(lua_State* L, const pkg::Info& i) {
    lua_createtable(L, 0, 8);
    setStr(L, "name", i.name);
    setStr(L, "version", i.version);
    setStr(L, "title", i.title.empty() ? i.name : i.title);
    setStr(L, "desc", i.desc);
    setStr(L, "author", i.author);
    if (!i.main.empty())
        setStr(L, "main", i.main);
    if (!i.appDir.empty())
        setStr(L, "app_dir", i.appDir);
    if (!i.source.empty())
        setStr(L, "source", i.source);
    pushList(L, i.depends);
    lua_setfield(L, -2, "depends");
    pushList(L, i.needs);
    lua_setfield(L, -2, "requires");
    if (!i.root.empty())
        setStr(L, "root", i.root);
}

int failRes(lua_State* L, const std::string& e) {
    lua_pushnil(L);
    lua_pushlstring(L, e.data(), e.size());
    return 2;
}

bool isZip(const char* s) {
    const size_t n = strlen(s);
    return n > 4 && (strcmp(s + n - 4, ".zip") == 0 || strcmp(s + n - 4, ".ZIP") == 0);
}

const char* argPath(lua_State* L, int i) {
    const char* p = luaL_checkstring(L, i);
    {
        const std::string r = resolve(L, p);
        lua_pushlstring(L, r.data(), r.size());
    }
    lua_replace(L, i);
    return lua_tostring(L, i);
}

int pkg_list(lua_State* L) {
    auto* v = box<std::vector<pkg::Info>>(L);
    *v = pkg::installed();
    lua_createtable(L, int(v->size()), 0);
    for (size_t k = 0; k < v->size(); k++) {
        pushInfo(L, (*v)[k]);
        lua_rawseti(L, -2, lua_Integer(k + 1));
    }
    return 1;
}

int pkg_info(lua_State* L) {
    const char* what = luaL_checkstring(L, 1);
    if (isZip(what))
        what = argPath(L, 1);
    auto* i = box<pkg::Info>(L);
    auto* err = box<std::string>(L);
#if NILKA_LITE
    if (isZip(what)) // архів читає окремий стан Lua й розпакувальник
        lua_gc(L, LUA_GCCOLLECT);
#endif
    const bool ok = isZip(what) ? pkg::readPackage(what, *i, err) : pkg::get(what, *i);
    if (!ok)
        return failRes(L, err->empty() ? std::string(what) + ": not installed" : *err);
    if (!isZip(what))
        i->permissions = perm::packageNeeds(i->name);
    pushInfo(L, *i);
    lua_createtable(L, int(i->permissions.size()), 0);
    for (size_t k = 0; k < i->permissions.size(); k++) {
        lua_createtable(L, 0, 2);
        setStr(L, "name", i->permissions[k].name);
        setStr(L, "reason", i->permissions[k].reason);
        lua_rawseti(L, -2, lua_Integer(k + 1));
    }
    lua_setfield(L, -2, "permissions");
    return 1;
}

int pkg_files(lua_State* L) {
    const char* name = luaL_checkstring(L, 1);
    auto* v = box<std::vector<std::string>>(L);
    *v = pkg::files(name);
    lua_createtable(L, int(v->size()), 0);
    for (size_t k = 0; k < v->size(); k++) {
        lua_pushlstring(L, (*v)[k].data(), (*v)[k].size());
        lua_rawseti(L, -2, lua_Integer(k + 1));
    }
    return 1;
}

// pkg.install(zip [, force | {force=, nodeps=, root=, source=}])
// Пакет міг принести / забрати віджети статусбару (statusbar/) — хост перечитає список
void widgetsChanged() {
#if NILKA_HAS_DISPLAY
    ui::statusbar::reload();
#endif
}

int pkg_install(lua_State* L) {
    const char* zip = argPath(L, 1);
    lua_settop(L, 2); // box() кладе userdata на стек — без другого аргументу вона стала б індексом 2 (force)
    auto* o = box<pkg::Options>(L);
    if (lua_istable(L, 2)) {
        lua_getfield(L, 2, "force");
        o->force = lua_toboolean(L, -1);
        lua_getfield(L, 2, "nodeps");
        o->noDeps = lua_toboolean(L, -1);
        lua_getfield(L, 2, "root");
        o->root = lua_toboolean(L, -1);
        lua_getfield(L, 2, "source");
        if (lua_type(L, -1) == LUA_TSTRING)
            o->source = lua_tostring(L, -1);
        lua_pop(L, 4);
    } else {
        o->force = lua_toboolean(L, 2);
    }
    auto* err = box<std::string>(L);
#if NILKA_LITE
    lua_gc(L, LUA_GCCOLLECT);
#endif
    if (!pkg::install(zip, context(L)->out, *o, err))
        return failRes(L, *err);
    widgetsChanged();
    lua_pushboolean(L, 1);
    return 1;
}

int pkg_remove(lua_State* L) {
    const char* name = luaL_checkstring(L, 1);
    const bool purge = lua_toboolean(L, 2);
    auto* err = box<std::string>(L);
    if (!pkg::remove(name, purge, context(L)->out, err))
        return failRes(L, *err);
    widgetsChanged();
    lua_pushboolean(L, 1);
    return 1;
}

// pkg.owner(path) -> ім'я пакета | nil
int pkg_owner(lua_State* L) {
    const char* p = argPath(L, 1);
    auto* o = box<std::string>(L);
    *o = pkg::owner(p);
    if (o->empty())
        lua_pushnil(L);
    else
        lua_pushlstring(L, o->data(), o->size());
    return 1;
}

// pkg.data_dirs(name) -> {"/home/nilka/appdata/...", ...} — наявні папки даних застосунку (усіх користувачів)
int pkg_data_dirs(lua_State* L) {
    const char* name = luaL_checkstring(L, 1);
    auto* v = box<std::vector<std::string>>(L);
    *v = pkg::dataDirs(name);
    lua_createtable(L, int(v->size()), 0);
    for (size_t k = 0; k < v->size(); k++) {
        lua_pushlstring(L, (*v)[k].data(), (*v)[k].size());
        lua_rawseti(L, -2, lua_Integer(k + 1));
    }
    return 1;
}

int pkg_compare(lua_State* L) {
    const char* a = luaL_checkstring(L, 1);
    const char* b = luaL_checkstring(L, 2);
    const int c = pkg::compareVersions(a, b);
    lua_pushinteger(L, c < 0 ? -1 : c > 0 ? 1 : 0);
    return 1;
}

// pkg.dep("uart>=1.1") -> "uart", ">=", "1.1" | nil (не залежність); без версії — лише ім'я
int pkg_dep(lua_State* L) {
    const char* d = luaL_checkstring(L, 1);
    auto* f = box<std::vector<std::string>>(L);
    f->resize(3);
    if (!pkg::parseDep(d, (*f)[0], (*f)[1], (*f)[2])) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushlstring(L, (*f)[0].data(), (*f)[0].size());
    if ((*f)[1].empty())
        return 1;
    lua_pushlstring(L, (*f)[1].data(), (*f)[1].size());
    lua_pushlstring(L, (*f)[2].data(), (*f)[2].size());
    return 3;
}

// pkg.satisfies(version, op, ver) -> bool (op nil — будь-яка версія)
int pkg_satisfies(lua_State* L) {
    const char* v = luaL_checkstring(L, 1);
    const char* op = luaL_optstring(L, 2, "");
    const char* want = luaL_optstring(L, 3, "");
    lua_pushboolean(L, pkg::versionOk(v, op, want));
    return 1;
}

// pkg.needed_by(name) -> {встановлені пакети, що від нього залежать}
int pkg_needed_by(lua_State* L) {
    const char* n = luaL_checkstring(L, 1);
    auto* v = box<std::vector<std::string>>(L);
    *v = pkg::neededBy(n);
    pushList(L, *v);
    return 1;
}

// pkg.dirs() -> {apps, bin, lib, themes, desklets, applets, keyboards, settings, man} — куди ставиться вміст пакетів
int pkg_dirs(lua_State* L) {
    lua_newtable(L);
    const std::string d[] = {pkg::appsRoot(), pkg::binDir(), pkg::libDir(), pkg::themesDir(), pkg::deskletsDir(), pkg::appletsDir(), pkg::keyboardsDir(), pkg::settingsDir(), pkg::manDir()};
    const char* k[] = {"apps", "bin", "lib", "themes", "desklets", "applets", "keyboards", "settings", "man"};
    for (int i = 0; i < 9; i++) {
        lua_pushlstring(L, d[i].data(), d[i].size());
        lua_setfield(L, -2, k[i]);
    }
    return 1;
}

// ---------------------------------------------------------------- desktop

std::string desktopDir() {
    return users::desktop();
}

int desk_add(lua_State* L) {
    const char* target = argPath(L, 1);
    const char* args = luaL_optstring(L, 2, "");
    auto* s = box<std::string>(L);
    fs::Entry e;
    if (!fs::stat(target, e))
        return failRes(L, std::string(target) + ": not found");
    *s = fs::makeLink(users::desktop(true), target, args);
    if (s->empty())
        return failRes(L, "can't create shortcut");
    users::desktopChanged();
    lua_pushlstring(L, s->data(), s->size());
    return 1;
}

// Ярлики (і файли) робочого столу: file, target, args
struct DeskItem {
    std::string file, target, args;
};

void deskItems(std::vector<DeskItem>& out) {
    std::vector<fs::Entry> es;
    fs::list(desktopDir(), es);
    for (const fs::Entry& e : es) {
        DeskItem d;
        d.file = fs::join(desktopDir(), e.name);
        if (fs::isLink(d.file)) {
            d.target = fs::readLink(d.file);
            d.args = fs::readLinkArgs(d.file);
        } else {
            d.target = d.file;
        }
        out.push_back(d);
    }
}

int desk_list(lua_State* L) {
    auto* v = box<std::vector<DeskItem>>(L);
    deskItems(*v);
    lua_createtable(L, int(v->size()), 0);
    for (size_t k = 0; k < v->size(); k++) {
        lua_createtable(L, 0, 3);
        setStr(L, "file", (*v)[k].file);
        setStr(L, "target", (*v)[k].target);
        if (!(*v)[k].args.empty())
            setStr(L, "args", (*v)[k].args);
        lua_rawseti(L, -2, lua_Integer(k + 1));
    }
    return 1;
}

int desk_remove(lua_State* L) {
    const char* what = argPath(L, 1);
    auto* v = box<std::vector<DeskItem>>(L);
    deskItems(*v);
    const bool found = std::any_of(v->begin(), v->end(), [&](const DeskItem& d) { return d.file == what || d.target == what; });
    if (found && !users::hasOwnDesktop()) { // типовий стіл (/rom) — спершу своя копія
        users::desktop(true);
        v->clear();
        deskItems(*v);
    }
    auto* same = box<std::string>(L); // файл типового стола — той самий у своїй копії
    *same = what;
    const size_t dl = strlen(users::DEFAULT_DESKTOP);
    if (!strncmp(what, users::DEFAULT_DESKTOP, dl) && what[dl] == '/')
        *same = users::desktop() + (what + dl);
    int n = 0;
    for (const DeskItem& d : *v)
        if (fs::isLink(d.file) && (d.file == *same || d.target == what) && fs::remove(d.file))
            n++;
    if (n)
        users::desktopChanged();
    lua_pushinteger(L, n);
    return 1;
}

int desk_has(lua_State* L) {
    const char* what = argPath(L, 1);
    auto* v = box<std::vector<DeskItem>>(L);
    deskItems(*v);
    bool has = false;
    for (const DeskItem& d : *v)
        has = has || d.target == what || d.file == what;
    lua_pushboolean(L, has);
    return 1;
}

} // namespace

static void openPkg(lua_State* L) {
    static const luaL_Reg pkgFns[] = {
        {"list", pkg_list},       {"info", pkg_info},       {"files", pkg_files},     {"install", pkg_install},
        {"remove", pkg_remove},   {"compare", pkg_compare}, {"dep", pkg_dep}, {"satisfies", pkg_satisfies}, {"needed_by", pkg_needed_by}, {"owner", pkg_owner},
        {"data_dirs", pkg_data_dirs}, {"dirs", pkg_dirs}, {nullptr, nullptr},
    };
    luaL_newlib(L, pkgFns);
    lua_setglobal(L, "pkg");
}

static void openDesktop(lua_State* L) {
    static const luaL_Reg deskFns[] = {
        {"add", desk_add}, {"remove", desk_remove}, {"list", desk_list}, {"has", desk_has}, {nullptr, nullptr},
    };
    luaL_newlib(L, deskFns);
#if NILKA_HAS_DISPLAY
    desktopHost(L);
#endif
    lua_setglobal(L, "desktop");
}

extern const Module PKG_MODULES[];
const Module PKG_MODULES[] = {
    {"pkg", openPkg},
    {"desktop", openDesktop},
    {nullptr, nullptr},
};

} // namespace luart
