#pragma once
// Переклади Lua-застосунків (як gettext): ключ — англійський текст, без перекладу — він сам.
//   у скрипті:   text(_("Score: %d", score))        -- _(s, ...) = string.format(переклад(s), ...)
//   файл:        <папка скрипта>/lang/<скрипт>.<мова>.lua  або  <папка скрипта>/lang/<мова>.lua
//                return { ["Score: %d"] = "Рахунок: %d", ["Asteroids"] = "Астероїди" }
// Мова — системна (Параметри -> Пристрій -> Мова): "en" (за замовчуванням, файл не потрібен) або "uk".
// Маніфест (@name, @desc, назви / підказки / одиниці / варіанти @config) перекладається тим самим файлом.
// Файл читається окремим ізольованим станом Lua (без глобальних), результат кешується (шлях + розмір).
#include <map>
#include <string>

namespace luart {

const char* langCode(); // "en" | "uk"
std::string langFile(const std::string& script); // файл перекладу для поточної мови ("" — немає)
// Таблиця перекладів скрипта (копія з кешу; порожня — немає файлу / англійська без en.lua)
std::map<std::string, std::string> translations(const std::string& script);
std::string translate(const std::string& script, const std::string& text);

} // namespace luart
