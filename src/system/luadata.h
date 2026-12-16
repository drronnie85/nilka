#pragma once
// Файли-описи на Lua «лише дані» (теми, розкладки клавіатури): фрагмент "return {...}" виконується в окремому стані з
// порожнім оточенням (без функцій) і обмеженням кроків.
#include <string>

#include <lua.hpp>

namespace luadata {

// extract викликається з таблицею файла (аргумент 1) і out (upvalue 1, lightuserdata). Помилка — false і причина в err
bool load(const std::string& path, lua_CFunction extract, void* out, std::string* err = nullptr);
// Рядкове поле таблиці на вершині стеку; немає — ""
std::string field(lua_State* L, const char* key);

} // namespace luadata
