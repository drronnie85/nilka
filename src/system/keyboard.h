#pragma once
// Розкладки екранної клавіатури (dialogs/textinput). Розкладка — один Lua-файл лише з даними (system/luadata.h), id — ім'я файла:
//   return {
//     name = "Українська", short = "укр",                  -- назва в налаштуваннях; підпис на кнопці перемикання (до 4 літер)
//     rows = {"йцукенгшщзхї", "фівапролджєґ", "ячсмитьбю'.-"}, -- сітка прямокутного екрана: 1..4 ряди до 14 символів
//     ring = "абвгґ...'",                                  -- кільце круглого (до 48 символів); немає — rows підряд
//     upper = {["ß"] = "ẞ"},                               -- великі літери, яких система не виведе сама
//   }
// Ряд цифр, розділові знаки й службові кнопки — спільні для всіх. Де шукаються (перша з тим самим ім'ям перемагає):
// ~/.local/share/keyboards, /usr/share/keyboards (пакети: keyboards/ архіву), /rom/share/keyboards (en, uk).
// Увімкнено все, чого користувач не вимкнув (особисте "keyboard"/"off") — щойно встановлена працює одразу.
#include <string>
#include <vector>

namespace ui {
namespace keyboard {

using Chars = std::vector<std::string>; // по символу UTF-8

struct Layout {
    std::string id, name, shortName;
    std::vector<Chars> rows[2]; // [0] малі, [1] великі
    Chars ring[2];
};

struct Info {
    std::string id, name, shortName;
    bool enabled;
};

std::vector<Info> list(); // усі знайдені; вбудовані — першими
bool setEnabled(const std::string& id, bool on); // false — немає такої або вона остання ввімкнена
std::vector<Layout> active(); // увімкнені; щонайменше одна
std::string last(); // остання вживана (особисте "keyboard"/"last"), типово "en"
void setLast(const std::string& id);
Chars split(const std::string& s); // рядок на символи

} // namespace keyboard
} // namespace ui
