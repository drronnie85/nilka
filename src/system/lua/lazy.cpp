// Модулі Lua за потребою: ui, net, display... створюються, коли скрипт уперше до них звернувся (__index у _G), а не всі
// 45 у кожному стані — порожній стан був 103 КБ і ~270 мс на запуск.
//
// Безпека: модуль народжується «голим» і лише потім дістає обгортки rootOnly / дозволів, а скрипт на цей час уже
// виконується й міг змінити _G (__newindex перехопив би необгорнуту таблицю) чи поставити __gc. Тому:
//   - модуль створюється в закритому оточенні P (замість _G у реєстрі), у _G потрапляє вже захищеним;
//   - збирач сміття на цей час зупинено — жоден __gc скрипта не виконається;
//   - код, що створює модуль, не викликає й не читає через метатаблиці нічого, до чого скрипт має доступ (лише rawget);
//   - Lua-частини модулів мають _ENV = P: підміна глобальних math / fs у скрипті їх не стосується.
#include "runtime.h"

#include <string.h>

#include <lua.hpp>
#include <nilka.h>

namespace luart {

extern const Module CORE_MODULES[], DISPLAY_MODULES[], SOUND_MODULES[], MIC_MODULES[], IMU_MODULES[], COMM_MODULES[], EXT_MODULES[], NET_MODULES[],
    TERM_MODULES[], PKG_MODULES[], USERS_MODULES[], SETTINGS_MODULES[], KEIRA_MODULES[], PERM_MODULES[];

namespace {

const Module* const ALL[] = {CORE_MODULES, DISPLAY_MODULES, SOUND_MODULES, MIC_MODULES, IMU_MODULES, COMM_MODULES, EXT_MODULES, NET_MODULES,
                             TERM_MODULES, PKG_MODULES, USERS_MODULES, SETTINGS_MODULES, KEIRA_MODULES, PERM_MODULES};

char PRIVATE_KEY; // реєстр: P

const Module* findModule(const char* name) {
    for (const Module* list : ALL)
        for (const Module* m = list; m->name; m++)
            if (strcmp(m->name, name) == 0)
                return m;
    return nullptr;
}

// upvalue немає; арг. 1 — lightuserdata(Module): створити й захистити все, що робить цей opener
int openModule(lua_State* L) {
    const Module* m = static_cast<const Module*>(lua_touserdata(L, 1));
    lua_settop(L, 0);
    m->open(L);
    for (const Module* list : ALL)
        for (const Module* o = list; o->name; o++)
            if (o->open == m->open) {
                protectModule(L, o->name);
                guardModule(L, o->name);
            }
    return 0;
}

// Модуль name — на стек (nil — такого немає)
void pushModule(lua_State* L, const char* name) {
    lua_rawgetp(L, LUA_REGISTRYINDEX, &PRIVATE_KEY);
    lua_pushstring(L, name);
    if (lua_rawget(L, -2) == LUA_TNIL) {
        const Module* m = findModule(name);
        // Після lua_close нові __gc уже не викликаються: сокети й порти нікому було б закрити
        if (m && !(m->closes && context(L)->closing)) {
            lua_pop(L, 1);
            lua_pushcfunction(L, openModule);
            lua_pushlightuserdata(L, const_cast<Module*>(m));
            lazyCall(L, 1, 0);
            lua_pushstring(L, name);
            lua_rawget(L, -2);
        }
    }
    lua_remove(L, -2);
}

int l_index(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    if (lua_type(L, 2) != LUA_TSTRING || !findModule(lua_tostring(L, 2)))
        return 0;
    pushModule(L, lua_tostring(L, 2));
    lua_pushvalue(L, 2);
    lua_pushvalue(L, -2);
    lua_rawset(L, 1);
    return 1;
}

// Усі модулі в _G (на стеку, idx): перелік pairs(_G) і заміна метатаблиці _G бачать те саме, що й колись
void openAll(lua_State* L, int idx) {
    for (const Module* list : ALL)
        for (const Module* m = list; m->name; m++) {
            lua_pushstring(L, m->name);
            if (lua_rawget(L, idx) == LUA_TNIL) {
                lua_pushstring(L, m->name);
                pushModule(L, m->name);
                lua_rawset(L, idx);
            }
            lua_pop(L, 1);
        }
}

int pushNext(lua_State* L) {
    lua_getglobal(L, "next");
    lua_pushvalue(L, 1);
    lua_pushnil(L);
    return 3;
}

int l_pairs(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    openAll(L, 1);
    return pushNext(L);
}

// setmetatable як у Lua; чужа метатаблиця для _G (strict.lua) забрала б наш __index — спершу створити все
int l_setmetatable(lua_State* L) {
    const int t = lua_type(L, 2);
    luaL_checktype(L, 1, LUA_TTABLE);
    luaL_argexpected(L, t == LUA_TNIL || t == LUA_TTABLE, 2, "nil or table");
    if (luaL_getmetafield(L, 1, "__metatable") != LUA_TNIL)
        return luaL_error(L, "cannot change a protected metatable");
    lua_pushglobaltable(L);
    const bool globals = lua_rawequal(L, 1, -1);
    lua_pop(L, 1);
    if (globals) {
        const bool same = lua_getmetatable(L, 1) && lua_rawequal(L, 2, -1);
        lua_settop(L, 2);
        if (!same)
            openAll(L, 1);
    }
    lua_settop(L, 2);
    lua_setmetatable(L, 1);
    return 1;
}

// Поля таблиці за потребою: upvalue 1 — імена (const char* const*), 2 — loader() -> таблиця полів.
// Уже наявні (скрипт поклав свої) не чіпаємо.
void loadFields(lua_State* L) {
    lua_pushvalue(L, lua_upvalueindex(2));
    lazyCall(L, 0, 1);
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        return;
    }
    for (auto* n = static_cast<const char* const*>(lua_touserdata(L, lua_upvalueindex(1))); *n; n++) {
        lua_pushstring(L, *n);
        const bool have = lua_rawget(L, 1) != LUA_TNIL;
        lua_pop(L, 1);
        if (have)
            continue;
        lua_pushstring(L, *n);
        lua_pushvalue(L, -1);
        lua_rawget(L, -3);
        lua_rawset(L, 1);
    }
    lua_pop(L, 1);
}

int l_fieldIndex(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    if (lua_type(L, 2) == LUA_TSTRING) {
        const char* k = lua_tostring(L, 2);
        for (auto* n = static_cast<const char* const*>(lua_touserdata(L, lua_upvalueindex(1))); *n; n++)
            if (strcmp(*n, k) == 0) {
                loadFields(L);
                lua_pushvalue(L, 2);
                lua_rawget(L, 1);
                return 1;
            }
    }
    if (lua_isnil(L, lua_upvalueindex(3)))
        return 0;
    lua_pushvalue(L, lua_upvalueindex(3)); // власний __index таблиці (display.width)
    lua_insert(L, 1);
    lua_call(L, lua_gettop(L) - 1, 1);
    return 1;
}

int l_fieldPairs(lua_State* L) {
    luaL_checktype(L, 1, LUA_TTABLE);
    loadFields(L);
    return pushNext(L);
}

} // namespace

void lazyCall(lua_State* L, int nargs, int nresults) {
    luaL_checkstack(L, 8, nullptr);
    const int fn = lua_gettop(L) - nargs;
    lua_pushglobaltable(L); // у вкладеному виклику це вже P
    lua_insert(L, fn);
    const int saved = fn;
    lua_rawgetp(L, LUA_REGISTRYINDEX, &PRIVATE_KEY);
    const bool gc = lua_gc(L, LUA_GCISRUNNING) == 1;
    lua_gc(L, LUA_GCSTOP);
    lua_rawseti(L, LUA_REGISTRYINDEX, LUA_RIDX_GLOBALS); // наявний елемент — пам'яті не просить
    const int st = lua_pcall(L, nargs, nresults, 0);
    lua_pushvalue(L, saved);
    lua_rawseti(L, LUA_REGISTRYINDEX, LUA_RIDX_GLOBALS);
    if (gc)
        lua_gc(L, LUA_GCRESTART);
    lua_remove(L, saved);
    if (st != LUA_OK)
        lua_error(L);
}

void lazyFields(lua_State* L, const char* const* names, lua_CFunction loader, lua_CFunction index) {
    const int t = lua_gettop(L);
    lua_createtable(L, 0, 2);
    for (int i = 0; i < 2; i++) {
        lua_pushlightuserdata(L, const_cast<char const**>(names));
        lua_pushcfunction(L, loader);
        if (index)
            lua_pushcfunction(L, index);
        else
            lua_pushnil(L);
        lua_pushcclosure(L, i ? l_fieldPairs : l_fieldIndex, 3);
        lua_setfield(L, -2, i ? "__pairs" : "__index");
    }
    lua_setmetatable(L, t);
}

void openLazy(lua_State* L) {
    // P: базові функції й таблиці, якими вони є до коду скрипта
    lua_newtable(L);
    lua_pushglobaltable(L);
    lua_pushnil(L);
    while (lua_next(L, -2)) {
        lua_pushvalue(L, -2);
        lua_insert(L, -2);
        lua_rawset(L, -5);
    }
    lua_createtable(L, 0, 1);
    lua_pushcfunction(L, l_index);
    lua_setfield(L, -2, "__index");
    lua_setmetatable(L, -3);

    lua_createtable(L, 0, 3); // __newindex додасть load_state
    lua_pushcfunction(L, l_index);
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, l_pairs);
    lua_setfield(L, -2, "__pairs");
    lua_setmetatable(L, -2);
    lua_pop(L, 1);
    lua_rawsetp(L, LUA_REGISTRYINDEX, &PRIVATE_KEY);
    lua_register(L, "setmetatable", l_setmetatable);
}

} // namespace luart
