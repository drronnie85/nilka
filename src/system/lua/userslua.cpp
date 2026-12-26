// Lua: users (користувачі й групи, src/system/users).
//   users.current() -> name;  users.uid() -> число;  users.is_root() -> bool
//   users.list() -> {{name, uid, gid, home, shell, system}, ...} (system — службовий, не людина);  users.find(name) -> таблиця | nil
//   users.groups() -> {{name, gid, members = {...}}, ...};  users.groups_of(name) -> {group, ...}
//   users.can_sudo(name) -> bool;  users.has_password(name) -> bool
//   users.set_password(name, new [, old]) -> true | nil, err  (root — без old; сам користувач — з old)
//   users.add(name) / users.remove(name) / users.add_to_group(user, group) / users.remove_from_group(user, group)
//     -> true | nil, err  (лише root)
// Помилки Lua — longjmp: C++-рядки живуть лише в noinline-функціях без викликів, що кидають.
#include <string.h>

#include <lua.hpp>

#include "runtime.h"
#include "system/users.h"

#ifdef _MSC_VER
#define NOINLINE __declspec(noinline)
#else
#define NOINLINE __attribute__((noinline))
#endif

namespace luart {

namespace {

struct Result {
    bool ok;
    char err[96];
};

void pushResult(lua_State* L, const Result& r, int& n) {
    if (r.ok) {
        lua_pushboolean(L, 1);
        n = 1;
    } else {
        lua_pushnil(L);
        lua_pushstring(L, r.err);
        n = 2;
    }
}

void setErr(Result& r, const std::string& e) {
    strncpy(r.err, e.c_str(), sizeof(r.err) - 1);
    r.err[sizeof(r.err) - 1] = 0;
}

NOINLINE void pushUser(lua_State* L, const users::User& u) {
    lua_createtable(L, 0, 6);
    lua_pushstring(L, u.name.c_str());
    lua_setfield(L, -2, "name");
    lua_pushinteger(L, u.uid);
    lua_setfield(L, -2, "uid");
    lua_pushinteger(L, u.gid);
    lua_setfield(L, -2, "gid");
    lua_pushstring(L, u.home.c_str());
    lua_setfield(L, -2, "home");
    lua_pushstring(L, u.shell.c_str());
    lua_setfield(L, -2, "shell");
    lua_pushboolean(L, users::isSystem(u.name));
    lua_setfield(L, -2, "system");
}

NOINLINE void pushUsers(lua_State* L) {
    const auto all = users::list();
    lua_createtable(L, int(all.size()), 0);
    for (size_t i = 0; i < all.size(); i++) {
        pushUser(L, all[i]);
        lua_rawseti(L, -2, lua_Integer(i + 1));
    }
}

NOINLINE bool pushFind(lua_State* L, const char* name) {
    users::User u;
    if (!users::find(name, u))
        return false;
    pushUser(L, u);
    return true;
}

NOINLINE void pushStrings(lua_State* L, const std::vector<std::string>& v) {
    lua_createtable(L, int(v.size()), 0);
    for (size_t i = 0; i < v.size(); i++) {
        lua_pushstring(L, v[i].c_str());
        lua_rawseti(L, -2, lua_Integer(i + 1));
    }
}

NOINLINE void pushGroups(lua_State* L) {
    const auto all = users::groups();
    lua_createtable(L, int(all.size()), 0);
    for (size_t i = 0; i < all.size(); i++) {
        lua_createtable(L, 0, 3);
        lua_pushstring(L, all[i].name.c_str());
        lua_setfield(L, -2, "name");
        lua_pushinteger(L, all[i].gid);
        lua_setfield(L, -2, "gid");
        pushStrings(L, all[i].members);
        lua_setfield(L, -2, "members");
        lua_rawseti(L, -2, lua_Integer(i + 1));
    }
}

NOINLINE void pushGroupsOf(lua_State* L, const char* name) {
    pushStrings(L, users::groupsOf(name));
}

NOINLINE void pushCurrent(lua_State* L) {
    lua_pushstring(L, users::currentName().c_str());
}

NOINLINE bool canSudo(const char* name) {
    return users::canSudo(name);
}

NOINLINE bool hasPassword(const char* name) {
    return users::hasPassword(name);
}

NOINLINE Result setPassword(const char* name, const char* pass, const char* old) {
    Result r{false, {0}};
    if (!users::isRoot()) {
        if (users::currentName() != name) {
            setErr(r, "permission denied");
            return r;
        }
        if (!old || !users::check(name, old)) {
            setErr(r, "authentication failure");
            return r;
        }
    }
    std::string e;
    r.ok = users::setPassword(name, pass, &e);
    if (!r.ok)
        setErr(r, e);
    return r;
}

enum class Op { Add, Remove, AddToGroup, RemoveFromGroup, Enable, Disable };

NOINLINE Result change(Op op, const char* a, const char* b) {
    Result r{false, {0}};
    std::string e;
    switch (op) {
        case Op::Add: r.ok = users::add(a, &e); break;
        case Op::Remove: r.ok = users::remove(a, &e); break;
        case Op::AddToGroup: r.ok = users::addToGroup(a, b, &e); break;
        case Op::RemoveFromGroup: r.ok = users::removeFromGroup(a, b, &e); break;
        case Op::Enable: r.ok = users::setEnabled(a, true, &e); break;
        case Op::Disable: r.ok = users::setEnabled(a, false, &e); break;
    }
    if (!r.ok)
        setErr(r, e);
    return r;
}

int u_current(lua_State* L) {
    pushCurrent(L);
    return 1;
}

int u_uid(lua_State* L) {
    lua_pushinteger(L, users::current());
    return 1;
}

int u_is_root(lua_State* L) {
    lua_pushboolean(L, users::isRoot());
    return 1;
}

int u_list(lua_State* L) {
    pushUsers(L);
    return 1;
}

int u_find(lua_State* L) {
    const char* name = luaL_checkstring(L, 1);
    if (!pushFind(L, name))
        lua_pushnil(L);
    return 1;
}

int u_groups(lua_State* L) {
    pushGroups(L);
    return 1;
}

int u_groups_of(lua_State* L) {
    pushGroupsOf(L, luaL_checkstring(L, 1));
    return 1;
}

int u_can_sudo(lua_State* L) {
    lua_pushboolean(L, canSudo(luaL_checkstring(L, 1)));
    return 1;
}

int u_has_password(lua_State* L) {
    lua_pushboolean(L, hasPassword(luaL_checkstring(L, 1)));
    return 1;
}

int u_set_password(lua_State* L) {
    const char* name = luaL_checkstring(L, 1);
    const char* pass = luaL_checkstring(L, 2);
    const char* old = luaL_optstring(L, 3, nullptr);
    int n = 0;
    pushResult(L, setPassword(name, pass, old), n);
    return n;
}

int u_enabled(lua_State* L) {
    lua_pushboolean(L, users::enabled(luaL_checkstring(L, 1)));
    return 1;
}

// users.session() -> хто в інтерфейсі | nil; users.auto_login() -> ім'я | "" (вибір при старті)
int u_session(lua_State* L) {
    {
        const std::string s = users::session();
        if (s.empty())
            lua_pushnil(L);
        else
            lua_pushstring(L, s.c_str());
    }
    return 1;
}

int u_auto_login(lua_State* L) {
    {
        const std::string s = users::autoLogin();
        lua_pushstring(L, s.c_str());
    }
    return 1;
}

// users.set_auto_login(name | "") — лише root; name — увімкнений користувач
int u_set_auto_login(lua_State* L) {
    const char* name = luaL_checkstring(L, 1);
    if (!users::isRoot())
        return luaL_error(L, "permission denied");
    if (name[0] && !users::enabled(name)) {
        lua_pushnil(L);
        lua_pushfstring(L, "%s: no such enabled user", name);
        return 2;
    }
    users::setAutoLogin(name);
    lua_pushboolean(L, 1);
    return 1;
}

template <Op op>
int u_change(lua_State* L) {
    const char* a = luaL_checkstring(L, 1);
    const char* b = (op == Op::AddToGroup || op == Op::RemoveFromGroup) ? luaL_checkstring(L, 2) : "";
    int n = 0;
    pushResult(L, change(op, a, b), n);
    return n;
}

// users.set_enabled(name, bool) -> true | nil, помилка (root)
int u_set_enabled(lua_State* L) {
    const char* a = luaL_checkstring(L, 1);
    luaL_checkany(L, 2);
    int n = 0;
    pushResult(L, change(lua_toboolean(L, 2) ? Op::Enable : Op::Disable, a, ""), n);
    return n;
}

} // namespace

static void openUsers(lua_State* L) {
    static const luaL_Reg fns[] = {
        {"current", u_current},
        {"uid", u_uid},
        {"is_root", u_is_root},
        {"list", u_list},
        {"find", u_find},
        {"groups", u_groups},
        {"groups_of", u_groups_of},
        {"can_sudo", u_can_sudo},
        {"has_password", u_has_password},
        {"set_password", u_set_password},
        {"add", u_change<Op::Add>},
        {"remove", u_change<Op::Remove>},
        {"add_to_group", u_change<Op::AddToGroup>},
        {"remove_from_group", u_change<Op::RemoveFromGroup>},
        {"enabled", u_enabled},
        {"set_enabled", u_set_enabled},
        {"session", u_session},
        {"auto_login", u_auto_login},
        {"set_auto_login", u_set_auto_login},
        {nullptr, nullptr},
    };
    luaL_newlib(L, fns);
    lua_setglobal(L, "users");
}

extern const Module USERS_MODULES[];
const Module USERS_MODULES[] = {
    {"users", openUsers},
    {nullptr, nullptr},
};

} // namespace luart
