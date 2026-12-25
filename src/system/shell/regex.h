#pragma once
// Регулярні вирази оболонки (grep sed awk): . * + ? {N,M} [...] ( ) | ^ $ \d \w \s \b \< \>. Розширений запис (ERE).
// Час лінійний від довжини тексту (без повернень назад), пам'ять — від довжини виразу: рядок у мегабайт — не біда.
#include <stdint.h>

#include <string>
#include <vector>

namespace shell {

class Regex {
public:
    Regex() = default;
    explicit Regex(const std::string& re, bool ic = false);
    // Перший збіг від from. cap: [0],[1] — межі збігу, далі пари груп 1..9 (-1 — група не брала участі)
    bool find(const std::string& text, size_t from, std::vector<int>& cap) const;
    bool find(const std::string& text, size_t from, size_t& s, size_t& e) const;
    bool match(const std::string& text) const; // є збіг десь у тексті

    // Базовий запис (\( \) \{ \} \+ \? \| — особливі, без \ — звичайні) -> розширений.
    // loose — grep без -E: + ? | особливі й без похилої
    static std::string fromBasic(const std::string& re, bool loose = false);

private:
    enum Op : uint8_t { Atom, Split, Jmp, Save, Bol, Eol, WordB, WordStart, WordEnd, Match };
    struct Inst {
        Op op;
        int x = 0, y = 0; // Atom: зсув і довжина в re; Split/Jmp: відносні переходи; Save: номер
    };
    using Code = std::vector<Inst>;
    struct Compiler;
    std::string re;
    bool ic = false;
    Code code;
    int ncap = 2;
    int first = -1; // перший байт збігу, якщо він один (швидкий пропуск)
};

} // namespace shell
