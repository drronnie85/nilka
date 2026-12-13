#pragma once
// Термінал поверх Shell, незалежний від транспорту (telnet, COM-порт): посимвольне введення з редагуванням рядка.
// Клавіші (ESC [ x і ESC O x — обидва режими курсора; ESC [ n ~):
//   ←→ — курсор (по символах UTF-8), Home/End і ^A/^E, Backspace, Del, ^U — стерти до початку, ^K — до кінця,
//   ^W — слово ліворуч, ↑↓ — історія, Tab — доповнення (команда — перше слово, далі шляхи; кілька — спільна
//   частина, нема що додати — список варіантів), ^C — скинути рядок, ^D — вийти з REPL / завершити сесію, ^L — clear.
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
    ~Terminal(); // прибирає сеанс з таблиці процесів

    void start(); // банер і перше запрошення
    void key(uint8_t c); // один байт від користувача
    bool alive() const {
        return alive_ && !(sh.sig->load() & 2); // kill сеансу (ps) — закрити
    }
    Shell& shell() {
        return sh;
    }

private:
    enum class Esc { None, Esc, Csi, Ss3 };

    void promptNow();
    void submit();
    void historyStep(int dir);
    void loadHistory(); // після входу: останні рядки файлу історії; задовгий файл — обрізати
    void appendHistory(const std::string& l);
    void escape(char final, int param);
    void insert(const std::string& s);
    void eraseRange(size_t from, size_t to); // байти [from, to) рядка, курсор — на from
    void moveTo(size_t pos);
    void replaceLine(const std::string& s);
    void complete();
    void redraw(); // запрошення й рядок заново (після списку варіантів)
    size_t prevChar(size_t pos) const;
    size_t nextChar(size_t pos) const;

    Output& out;
    Shell sh;
    std::function<std::string()> password;
    std::string name;
    int pid = 0; // у таблиці процесів (після start)
    std::string line;
    size_t cur = 0; // курсор (байт у line, на межі символу)
    std::string utf8; // незавершений символ UTF-8
    size_t utf8Need = 0;
    int escParam = 0;
    std::deque<std::string> history;
    int histPos = -1;
    Esc esc = Esc::None;
    bool lastCr = false;
    bool login = false;
    bool alive_ = true;
    int tries = 0;
};

} // namespace shell
