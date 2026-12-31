#pragma once
#include "shell.h"

namespace shell {

struct Command {
    const char* name;
    const char* usage;
    void (*fn)(Shell& sh, const Args& args);
};

const Command* findCommand(const std::string& name);
const Command* commands(size_t& count);
// Лише root (users): інакше "CMD: permission denied (need root)", $? 1 -> false
bool needRoot(Shell& sh);
std::string quoteArg(const std::string& s); // слово для командного рядка (лапки, якщо треба)
// Чому fs::open(path, mode) не вдався — для повідомлень команд: "permission denied", "no such file"...
const char* openError(const std::string& path, const char* mode = "rb");
// Сирий ввід (rawKeys): ESC [ 8 ; рядки ; стовпці t — розмір вікна від Terminal::resize; -> довжина послідовності,
// 0 — не вона, -1 — ще не вся (cmd_screen.cpp)
int resizeSequence(const std::string& b, size_t at, int& rows, int& cols);
void cmdCdImpl(Shell& sh, const Args& a); // cmd_shell.cpp

} // namespace shell
