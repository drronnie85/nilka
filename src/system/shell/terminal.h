#pragma once
// Термінал поверх Shell, незалежний від транспорту (telnet, COM-порт): посимвольне введення з редагуванням рядка
// (backspace), історія ↑↓ (ESC [ A/B), ^C — скинути рядок, ^D — вийти з REPL / завершити сесію, логін паролем.
// Ехо робить термінал (клієнт telnet — у режимі без локального ехо; монітор COM-порту — теж).
#include <stdint.h>

#include <deque>
#include <functional>
#include <string>

#include "shell.h"

namespace shell {

class Terminal {
public:
    // password: порожня функція — без логіну; інакше повертає поточний пароль (порожній — теж без логіну).
    // name — для логу ("[telnet] 1.2.3.4 logged in")
    Terminal(Output& out, std::function<std::string()> password, std::string name);

    void start(); // банер і перше запрошення
    void key(uint8_t c); // один байт від користувача
    bool alive() const {
        return alive_;
    }
    Shell& shell() {
        return sh;
    }

private:
    enum class Esc { None, Esc, Csi };

    void promptNow();
    void submit();
    void historyStep(int dir);

    Output& out;
    Shell sh;
    std::function<std::string()> password;
    std::string name;
    std::string line;
    std::deque<std::string> history;
    int histPos = -1;
    Esc esc = Esc::None;
    bool lastCr = false;
    bool login = false;
    bool alive_ = true;
    int tries = 0;
};

} // namespace shell
