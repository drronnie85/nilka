#pragma once
// Енергонезалежні налаштування «простір/ключ -> рядок».
// ESP — NVS (Preferences: простір і ключ до 15 символів), симулятор — файл nilka_prefs.txt у робочій папці.
// Потокобезпечно.
#include <string>

namespace nilka {
namespace prefs {

std::string getString(const char* ns, const char* key, const char* def = "");
bool putString(const char* ns, const char* key, const std::string& value);
bool has(const char* ns, const char* key);
bool remove(const char* ns, const char* key);

int getInt(const char* ns, const char* key, int def = 0);
bool putInt(const char* ns, const char* key, int value);

} // namespace prefs
} // namespace nilka
