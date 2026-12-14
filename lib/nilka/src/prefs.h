#pragma once
// Енергонезалежні налаштування «простір/ключ -> рядок».
// ESP — NVS (Preferences: простір і ключ до 15 символів), симулятор — файл nilka_prefs.txt у робочій папці.
// Потокобезпечно.
#include <string>
#include <vector>

namespace nilka {
namespace prefs {

// Запис (put/remove/clear): root — будь-який простір; інші — лише свої особисті "u<uid>.*" (users::putPref*).
bool writable(const char* ns);

std::string getString(const char* ns, const char* key, const char* def = "");
bool putString(const char* ns, const char* key, const std::string& value);
bool has(const char* ns, const char* key);
bool remove(const char* ns, const char* key);

int getInt(const char* ns, const char* key, int def = 0);
bool putInt(const char* ns, const char* key, int value);

struct Item {
    std::string ns, key, value; // value — рядок (наші значення всі рядкові); чуже не-рядкове — "<type>"
};
std::vector<Item> list(const char* ns = nullptr); // nullptr — усі простори (ESP — і системні, напр. nvs.net80211)
bool clear(const char* ns); // видалити весь простір

} // namespace prefs
} // namespace nilka
