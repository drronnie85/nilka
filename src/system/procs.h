#pragma once
// Таблиця процесів (як у Linux ps / kill): Lua-скрипти (консоль, автозапуск, шпалери, shell), фонові команди
// оболонки (cmd &), завдання cron. PID — зростаючий номер. kill викликає зупинку процесу (Lua — переривання,
// команда — ^C); сам процес прибирає себе з таблиці, коли завершиться.
#include <stdint.h>

#include <functional>
#include <string>
#include <vector>

namespace procs {

struct Info {
    int pid;
    int parent; // 0 — немає
    std::string kind; // "lua", "job", "cron"
    std::string name; // команда / шлях скрипта
    uint32_t started; // os::millis() старту
};

int add(const std::string& kind, const std::string& name, std::function<void()> kill, int parent = 0);
void rename(int pid, const std::string& name);
void remove(int pid);
std::vector<Info> list();
bool kill(int pid); // false — немає такого
bool alive(int pid);

} // namespace procs
