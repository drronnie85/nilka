#pragma once
// Автозапуск — папка /home/autorun (як /etc/init.d): кожен .lua там стартує у своєму таску при старті системи,
// а «посилання» NAME.link (текст — шлях до скрипта, напр. "/sd/lua/clock.lua") запускає свою ціль.
// Вивід print/помилки — у лог (Serial). Скрипт може відкрити полотно (display.*) — тоді він на екрані, як звичайний.
// Кожен запущений скрипт — таск зі стеком 24 КБ у внутрішній RAM: багато одночасних не потягне.
#include <string>
#include <vector>

namespace autorun {

constexpr const char* DIR = "/home/autorun";

enum class State { Stopped, Running, Finished, Failed };

struct Entry {
    std::string file; // файл у DIR (".lua" чи ".link")
    std::string target; // що запускати
    bool link = false;
};

void begin(); // запустити все з DIR

std::vector<Entry> list();
bool add(const std::string& script); // посилання в DIR (+ одразу запустити); false — не вдалося
void remove(const Entry& e); // прибрати з DIR (посилання; скрипт у самій DIR — видаляється) і зупинити

State state(const std::string& target);
const char* stateName(State s); // англійською (для ui::tr)

} // namespace autorun
